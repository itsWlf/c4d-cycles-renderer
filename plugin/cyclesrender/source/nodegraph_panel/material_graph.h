// SPDX-License-Identifier: Apache-2.0
// The graph of a Cycles material for the node graph panel: the same graph Cinema 4D's Node Editor edits, read and changed
// through the public graph API. What the panel stores is in the graph too: a node's place where the Node Editor keeps it
// (nodespace/node_place.h), its size and open sections in an attribute of the panel's own on the node.
//
// Folders are the Node Editor's groups. The panel shows one level at a time: the graph's top, or the inside of a folder with its
// inputs and outputs as two nodes at the sides.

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

/// The kinds of node of the Cycles node space, by name, as GraphSource::GetAddable() gives them.
maxon::Result<void> GetAddableCyclesNodes(const SOCKET* match, ROWSIDE side, maxon::BaseArray<AddableNode>& nodes);

//----------------------------------------------------------------------------------------
/// The graph of one material.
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
	virtual maxon::Result<void> Apply(const PanelGraph& graph, const GraphEdit& edit) override;
	virtual maxon::Result<void> SetValue(const PanelGraph& graph, const RowRef& row, VALUESTEP step) override;
	virtual maxon::Result<void> CancelValue() override;
	virtual maxon::Result<void> PressButton(const PanelGraph& graph, const RowRef& row) override;
	virtual maxon::Result<void> StoreDisplay(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes) override;
	virtual maxon::Result<void> StoreWidth(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes) override;
	virtual maxon::Result<void> SetSolo(const PanelGraph& graph, maxon::Int node) override;
	virtual maxon::Result<void> GetAddable(const SOCKET* match, ROWSIDE side, maxon::BaseArray<AddableNode>& nodes) const override { return GetAddableCyclesNodes(match, side, nodes); }
	virtual maxon::Result<void> AddNode(const PanelGraph& graph, const maxon::String& id, maxon::Float x, maxon::Float y, const RowRef& wireFrom, const maxon::BaseArray<PanelWire>& remove, NodeKeys& made) override;
	virtual maxon::Result<void> Duplicate(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes, maxon::Float dx, maxon::Float dy, NodeKeys& made) override;
	virtual maxon::Result<void> MakeFolder(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes, NodeKeys& made) override;
	virtual maxon::Result<void> DissolveFolder(const PanelGraph& graph, maxon::Int node, NodeKeys& made) override;
	virtual void Enter(const PanelGraph& graph, maxon::Int node) override;
	virtual void Leave(maxon::Int depth) override;
	virtual maxon::Result<void> Drop(const PanelGraph& graph, const cinema::AtomArray& things, maxon::Float x, maxon::Float y, NodeKeys& made) override;
	virtual maxon::Result<void> DropFiles(const PanelGraph& graph, const maxon::BaseArray<maxon::Url>& files, const PictureTarget& target, const maxon::BaseArray<maxon::Vector2d>& places, NodeKeys& made) override;

private:
	/// Which side of the open folder a node of the graph loaded last stands for (PanelNode::border).
	enum class BORDER { NONE, INPUTS, OUTPUTS } MAXON_ENUM_LIST_CLASS(BORDER);

	/// The material's graph, or the view of it that the open folder is.
	maxon::Result<maxon::nodes::NodesGraphModelRef> GetModel() const;
	/// Goes out of folders that are gone, and gives the names of the ones that are open.
	maxon::Result<void> FindFolders(maxon::BaseArray<maxon::String>& names);
	/// Makes a new input or output of the open folder for the wire at @p row, a row of a node in it: with its name, its kind and, for an
	/// input, its value.
	maxon::Result<maxon::GraphNode> AddFolderPort(const maxon::nodes::NodesGraphModelRef& model, const PanelRow& row, BORDER border) const;
	/// The node soloed in the material: by this panel or by Cinema 4D's Node Editor. Empty: none.
	maxon::String GetSolo() const;
	maxon::Result<void> ReadPorts(const maxon::GraphNode& list, ROWSIDE side, PanelNode& entry, maxon::Bool values = false) const;
	maxon::Result<void> ReadBorders(const maxon::nodes::NodesGraphModelRef& model, PanelGraph& graph);
	maxon::Result<void> ReadNode(const maxon::GraphNode& node, PanelNode& entry) const;
	maxon::Result<void> ReadKnownNode(const maxon::GraphNode& node, const CyclesNode& definition, PanelNode& entry) const;
	maxon::Result<void> ReadWires(const maxon::nodes::NodesGraphModelRef& model, PanelGraph& graph) const;
	/// The node and the port in the graph as it is now; an error when either is gone.
	maxon::Result<maxon::GraphNode> FindNode(const maxon::nodes::NodesGraphModelRef& model, maxon::Int node) const;
	maxon::Result<maxon::GraphNode> FindPort(const maxon::nodes::NodesGraphModelRef& model, const PanelGraph& graph, const RowRef& row) const;
	/// The same, invalid when the port is gone.
	maxon::Result<maxon::GraphNode> LookUpPort(const maxon::nodes::NodesGraphModelRef& model, const PanelGraph& graph, const RowRef& row) const;
	/// Stores the place of @p node as it is in @p graph, and of every node that was arranged by Load(): it would jump else.
	maxon::Result<void> StorePlaces(const maxon::nodes::NodesGraphModelRef& model, const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes, maxon::Bool widths = false) const;
	maxon::Result<void> CollectNodes(const maxon::nodes::NodesGraphModelRef& model, const maxon::BaseArray<maxon::Int>& nodes, maxon::BaseArray<maxon::GraphNode>& found) const;
	/// Runs @p edit(model) as one undo step of the document, or without @p undo as a further part of the last one; an error in it
	/// leaves the graph as it was.
	template <typename EDIT> maxon::Result<void> Change(EDIT&& edit, maxon::Bool undo = true);

	cinema::AutoAlloc<cinema::BaseLink> _material;
	maxon::BaseArray<maxon::NodePath> _paths;		///< of the nodes loaded last, by their index
	maxon::BaseArray<maxon::Bool> _placed;			///< whether the node holds a place; the others were arranged by Load()
	maxon::BaseArray<BORDER> _borders;
	maxon::BaseArray<maxon::NodePath> _folders;	///< the open folder, last, and the ones it is in
	maxon::TimeStamp _stamp = 0;								///< the graph's when it was loaded last
	maxon::String _solo;												///< GetSolo() then
	maxon::Bool _entered = false;								///< another folder than the one loaded last
};

} // namespace cyclesrender

#endif // CYCLESRENDER_MATERIAL_GRAPH_H__
