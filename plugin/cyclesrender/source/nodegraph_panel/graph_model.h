// SPDX-License-Identifier: Apache-2.0
// What the node graph panel's canvas shows and what it can do to it: nodes with their rows (sockets and settings),
// wires, and the edits. The canvas knows a graph only through this file, so that another kind of graph (a compositor, a
// test) needs no other canvas.
//
// A graph is read as a whole (GraphSource::Load) into plain data. Nodes, rows and wires are named by their index in the
// graph loaded last; what has to survive a new load (the selection, the folded sections) is kept by PanelNode::key and
// PanelRow::id. After every edit the canvas loads the graph again.

#ifndef CYCLESRENDER_GRAPH_MODEL_H__
#define CYCLESRENDER_GRAPH_MODEL_H__

#include "c4d.h"

namespace cyclesrender
{

/// The kinds of socket, which decide a row's colour and what a wire may connect.
enum class SOCKET
{
	SHADER = 0,
	COLOR,
	VECTOR,
	NUMBER,
	INTEGER,
	SWITCH,
	TEXT,
	OTHER,				///< a socket of a node the panel does not know (a group, a rerouter): takes any wire
	NONE,					///< a setting, which takes no wire
	COUNT
} MAXON_ENUM_LIST(SOCKET);

/// On which side of a node a row has its socket.
enum class ROWSIDE
{
	SETTING = 0,	///< none
	INPUT,				///< left
	OUTPUT				///< right
} MAXON_ENUM_LIST(ROWSIDE);

/// What a row shows and changes its value with.
enum class CONTROL
{
	NONE = 0,
	NUMBER,				///< a number; PanelRow::slider says whether it has a range
	SWITCH,				///< a checkbox
	OPTION,				///< a drop-down
	COLOR,				///< a swatch
	VECTOR,				///< three numbers, only shown
	TEXT					///< a text, only shown
} MAXON_ENUM_LIST(CONTROL);

/// Blender's colour tag of a node: the colour of the bar below its title.
enum class NODETAG
{
	SHADER = 0,
	TEXTURE,
	INPUT,
	OUTPUT,
	COLOR,
	VECTOR,
	CONVERTER,
	GROUP,
	COUNT
} MAXON_ENUM_LIST(NODETAG);

/// A row of a node: a socket, a setting, or both a socket and the value it has while nothing is wired into it.
struct PanelRow
{
	maxon::String id;								///< the port's id, unique in the node
	maxon::String label;
	ROWSIDE side = ROWSIDE::SETTING;
	SOCKET socket = SOCKET::NONE;
	CONTROL control = CONTROL::NONE;
	maxon::Float number = 0.0;			///< CONTROL::NUMBER; of a SWITCH 0 or 1
	maxon::Bool whole = false;			///< the number is a whole one
	maxon::Bool slider = false;			///< the number has the range low to high
	maxon::Float low = 0.0;
	maxon::Float high = 1.0;
	maxon::Float step = 0.0;				///< the number's increment; 0 when none is known
	maxon::Vector vector;						///< CONTROL::VECTOR, and COLOR in the render space's numbers
	maxon::String text;							///< CONTROL::TEXT, and the identifier of the chosen OPTION
	maxon::String options;					///< CONTROL::OPTION: "IDENTIFIER|Label;IDENTIFIER|Label"
	maxon::Int section = NOTOK;			///< the section of the node the row is in
	maxon::Bool wired = false;			///< a wire ends or starts here: an input then shows no value
};

/// A foldable part of a node.
struct PanelSection
{
	maxon::String id;
	maxon::String title;
	maxon::Bool open = false;
};

/// A node.
struct PanelNode
{
	maxon::String key;							///< names the node from one load to the next
	maxon::String title;
	NODETAG tag = NODETAG::CONVERTER;
	maxon::Float x = 0.0;						///< the left edge, in the canvas's units: a pixel at 100 %
	maxon::Float y = 0.0;						///< the upper edge of the coloured bar
	maxon::BaseArray<PanelRow> rows;	///< from top to bottom; a section's rows follow each other
	maxon::BaseArray<PanelSection> sections;
};

/// A row of a node in the graph loaded last.
struct RowRef
{
	maxon::Int node = NOTOK;
	maxon::Int row = NOTOK;

	maxon::Bool IsValid() const { return node != NOTOK && row != NOTOK; }
	maxon::Bool operator ==(const RowRef& other) const { return node == other.node && row == other.row; }
	maxon::Bool operator !=(const RowRef& other) const { return !(*this == other); }
};

/// A wire from an output to an input.
struct PanelWire
{
	RowRef from;
	RowRef to;
};

/// A graph as it was read last.
struct PanelGraph
{
	maxon::String name;							///< the material's
	maxon::BaseArray<PanelNode> nodes;
	maxon::BaseArray<PanelWire> wires;

	/// The row @p ref names; it has to be valid.
	const PanelRow& GetRow(const RowRef& ref) const { return nodes[ref.node].rows[ref.row]; }
	/// The node called @p key, or NOTOK.
	maxon::Int FindNode(const maxon::String& key) const;
	/// The wire into the input @p to, or NOTOK.
	maxon::Int FindWireTo(const RowRef& to) const;
	/// Whether what node @p from gives reaches node @p to through the wires.
	maxon::Bool Reaches(maxon::Int from, maxon::Int to) const;
	/// Whether a wire may go between the two rows, in either order: an output and an input of two nodes whose kinds of socket
	/// go together, and which close no loop.
	maxon::Bool CanConnect(const RowRef& a, const RowRef& b) const;
};

/// Whether Blender takes a wire from a socket of kind @p from into one of kind @p to: numbers, colours, vectors and
/// switches turn into each other, a shader only goes into a shader, a text into a text.
maxon::Bool AreSocketsCompatible(SOCKET from, SOCKET to);

/// The options of a row (PanelRow::options) as pairs of identifier and label.
maxon::Result<void> SplitOptions(const maxon::String& options, maxon::BaseArray<maxon::Tuple<maxon::String, maxon::String>>& pairs);

/// A kind of node that can be added.
struct AddableNode
{
	maxon::String id;								///< what GraphSource::AddNode() takes
	maxon::String label;
	NODETAG tag = NODETAG::CONVERTER;
};

//----------------------------------------------------------------------------------------
/// Where a graph comes from and how it is changed. Everything runs on the main thread. Each edit is one undo step, and
/// is checked as a whole: an error leaves the graph as it was.
//----------------------------------------------------------------------------------------
class GraphSource
{
	MAXON_DISALLOW_COPY_AND_ASSIGN(GraphSource);

public:
	GraphSource() { }
	virtual ~GraphSource() { }

	/// Reads the graph.
	virtual maxon::Result<void> Load(PanelGraph& graph) = 0;

	/// Whether the graph may be another than Load() read last. Cheap: asked after every change of the document.
	virtual maxon::Bool HasChanged() const = 0;

	/// Stores the places of @p nodes as they are in @p graph.
	virtual maxon::Result<void> MoveNodes(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes) = 0;

	/// Stores the value of a row as it is in @p graph.
	virtual maxon::Result<void> SetValue(const PanelGraph& graph, const RowRef& row) = 0;

	/// Takes wires out and puts wires in, in this order. A wire put into an input replaces the one there.
	virtual maxon::Result<void> ChangeWires(const PanelGraph& graph, const maxon::BaseArray<PanelWire>& remove, const maxon::BaseArray<PanelWire>& add) = 0;

	/// The kinds of node AddNode() can add: all, or with @p match those with a socket that a wire from this kind of
	/// socket fits (@p side: the side the wire's loose end looks for).
	virtual maxon::Result<void> GetAddable(const SOCKET* match, ROWSIDE side, maxon::BaseArray<AddableNode>& nodes) const = 0;

	/// Adds a node at (@p x, @p y). With @p wireFrom, a row of @p graph, the first fitting socket of the new node is wired to it, and
	/// @p remove is taken out: all one step.
	virtual maxon::Result<void> AddNode(const PanelGraph& graph, const maxon::String& id, maxon::Float x, maxon::Float y, const RowRef& wireFrom, const maxon::BaseArray<PanelWire>& remove) = 0;
};

} // namespace cyclesrender

#endif // CYCLESRENDER_GRAPH_MODEL_H__
