// SPDX-License-Identifier: Apache-2.0
// The graph of a Cycles material for the node graph panel: the same graph Cinema 4D's Node Editor edits, read and changed
// through the public graph API. Nothing is stored apart from it but a node's place, where the Node Editor keeps it too
// (nodespace/node_place.h).

#ifndef CYCLESRENDER_MATERIAL_GRAPH_H__
#define CYCLESRENDER_MATERIAL_GRAPH_H__

#include "c4d.h"
#include "c4d_basematerial.h"
#include "maxon/nodesgraph.h"

#include "graph_model.h"

namespace cyclesrender
{

struct CyclesNode;

/// Whether @p material carries a graph of Cycles nodes.
maxon::Bool HasCyclesGraph(const cinema::BaseMaterial* material);

//----------------------------------------------------------------------------------------
/// The graph of one material. Shows the nodes at the graph's top; a group (a folder) is one node with the ports it has.
//----------------------------------------------------------------------------------------
class MaterialGraph : public GraphSource
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(MaterialGraph);

public:
	/// Follows @p material as long as it is in a document.
	explicit MaterialGraph(cinema::BaseMaterial* material);

	/// The material, or nullptr once it is gone. Ask each time: an undo puts another object in its place (measured), and the
	/// one from before is no longer in the document.
	cinema::BaseMaterial* GetMaterial() const;

	virtual maxon::Result<void> Load(PanelGraph& graph) override;
	virtual maxon::Bool HasChanged() const override;
	virtual maxon::Result<void> MoveNodes(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes) override;
	virtual maxon::Result<void> SetValue(const PanelGraph& graph, const RowRef& row) override;
	virtual maxon::Result<void> ChangeWires(const PanelGraph& graph, const maxon::BaseArray<PanelWire>& remove, const maxon::BaseArray<PanelWire>& add) override;
	virtual maxon::Result<void> GetAddable(const SOCKET* match, ROWSIDE side, maxon::BaseArray<AddableNode>& nodes) const override;
	virtual maxon::Result<void> AddNode(const PanelGraph& graph, const maxon::String& id, maxon::Float x, maxon::Float y, const RowRef& wireFrom, const maxon::BaseArray<PanelWire>& remove) override;

private:
	maxon::Result<maxon::nodes::NodesGraphModelRef> GetModel() const;
	maxon::Result<void> ReadNode(const maxon::GraphNode& node, PanelNode& entry) const;
	maxon::Result<void> ReadKnownNode(const maxon::GraphNode& node, const CyclesNode& definition, PanelNode& entry) const;
	maxon::Result<void> ReadWires(const maxon::nodes::NodesGraphModelRef& model, PanelGraph& graph) const;
	/// The node and the port in the graph as it is now; an error when either is gone.
	maxon::Result<maxon::GraphNode> FindNode(const maxon::nodes::NodesGraphModelRef& model, maxon::Int node) const;
	maxon::Result<maxon::GraphNode> FindPort(const maxon::nodes::NodesGraphModelRef& model, const PanelGraph& graph, const RowRef& row) const;
	/// Runs @p edit(model) as one undo step of the document; an error in it leaves the graph as it was.
	template <typename EDIT> maxon::Result<void> Change(EDIT&& edit);

	cinema::AutoAlloc<cinema::BaseLink> _material;
	maxon::BaseArray<maxon::NodePath> _paths;		///< of the nodes loaded last, by their index
	maxon::BaseArray<maxon::Bool> _placed;			///< whether the node holds a place; the others were arranged by Load()
	maxon::TimeStamp _stamp = 0;								///< the graph's when it was loaded last
};

} // namespace cyclesrender

#endif // CYCLESRENDER_MATERIAL_GRAPH_H__
