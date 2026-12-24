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
#include "maxon/url.h"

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
	VECTOR,				///< three numbers
	TEXT,					///< a text
	BUTTON				///< no value: something the node does (GraphSource::PressButton)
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
	maxon::Bool shownOnly = false;	///< the value cannot be typed here (a file, an object of the scene, a script)
	maxon::Bool fresh = false;			///< the empty place below a folder's own inputs or outputs: each wire into it makes a new one
};

/// A foldable part of a node.
struct PanelSection
{
	maxon::String id;
	maxon::String title;
	maxon::Bool open = false;
	maxon::Bool standard = false;	///< whether it is open on a new node
};

/// How much of itself a node shows: its size, as in Cinema 4D's Node Editor.
enum class NODESIZE
{
	SMALL = 1,		///< a small box: all inputs in one spot, all outputs in another
	WIRED = 2,		///< only the rows with a wire
	FULL = 3			///< everything
} MAXON_ENUM_LIST(NODESIZE);

/// The width of a node nobody has resized, in the canvas's units, and how far it can be dragged: at the narrowest the three numbers of a
/// vector can still be read, each with two digits.
static const maxon::Float NODE_WIDTH = 200.0;
static const maxon::Float NODE_NARROWEST = 160.0;
static const maxon::Float NODE_WIDEST = 800.0;

/// A node.
struct PanelNode
{
	maxon::String key;							///< names the node from one load to the next
	maxon::String title;
	NODETAG tag = NODETAG::CONVERTER;
	maxon::Float x = 0.0;						///< the left edge, in the canvas's units: a pixel at 100 %
	maxon::Float y = 0.0;						///< the upper edge of the coloured bar
	maxon::Float width = NODE_WIDTH;	///< NODE_NARROWEST to NODE_WIDEST
	maxon::BaseArray<PanelRow> rows;	///< from top to bottom; a section's rows follow each other
	maxon::BaseArray<PanelSection> sections;
	NODESIZE size = NODESIZE::FULL;
	maxon::Bool solo = false;				///< it is shown alone
	maxon::Bool folder = false;			///< GraphSource::Enter() goes into it
	maxon::Bool picture = false;		///< it holds a picture file
	maxon::Bool border = false;			///< the inputs or the outputs of the folder that is open: no node of its own, it can only be moved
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

	maxon::Bool operator ==(const PanelWire& other) const { return from == other.from && to == other.to; }
};

/// A graph as it was read last.
struct PanelGraph
{
	maxon::String name;							///< the material's
	maxon::BaseArray<maxon::String> folders;	///< the names of the open folder, last, and those it is in; empty at the top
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

/// Whether what @p from gives reaches @p to through @p wires, in a graph of @p count nodes.
maxon::Bool WiresReach(const maxon::BaseArray<PanelWire>& wires, maxon::Int count, maxon::Int from, maxon::Int to);

/// Whether Blender takes a wire from a socket of kind @p from into one of kind @p to: numbers, colours, vectors and
/// switches turn into each other, a shader only goes into a shader, a text into a text.
maxon::Bool AreSocketsCompatible(SOCKET from, SOCKET to);

/// The distance from a node to the one it feeds, for nodes placed by themselves, and the height kept for one.
static const maxon::Float NODE_COLUMN = 260.0;
static const maxon::Float NODE_ROOM = 340.0;

/// The name of a category of nodes: "Shader", "Texture", ...
maxon::String GetTagName(NODETAG tag);

/// A colour as the material holds it (linear light) as a screen shows it, and back: the sRGB curve, for swatches and the colour dialog.
maxon::Vector LinearToShown(const maxon::Vector& linear);
maxon::Vector ShownToLinear(const maxon::Vector& shown);

/// The options of a row (PanelRow::options) as pairs of identifier and label.
maxon::Result<void> SplitOptions(const maxon::String& options, maxon::BaseArray<maxon::Tuple<maxon::String, maxon::String>>& pairs);

/// A kind of node that can be added.
struct AddableNode
{
	maxon::String id;								///< what GraphSource::AddNode() takes
	maxon::String label;
	NODETAG tag = NODETAG::CONVERTER;
};

/// Keys of nodes (PanelNode::key) an edit has made.
using NodeKeys = maxon::BaseArray<maxon::String>;

/// A change of places and wires. Carried out in this order: wires out, nodes deleted, wires in, places.
struct GraphEdit
{
	maxon::BaseArray<PanelWire> remove;
	maxon::BaseArray<maxon::Int> erase;		///< nodes to delete
	maxon::BaseArray<PanelWire> add;			///< a wire put into an input replaces the one there; at a PanelRow::fresh each makes its own input or output
	maxon::BaseArray<maxon::Int> move;		///< nodes whose places are stored as they are in the graph

	maxon::Bool IsEmpty() const { return remove.IsEmpty() && erase.IsEmpty() && add.IsEmpty() && move.IsEmpty(); }
};

/// What a picture is for in the input it is wired to, which decides how it is read and what goes between.
enum class PICTUREUSE
{
	COLOR = 0,		///< a colour, as a new node reads it
	DATA,					///< numbers: read without a colour space
	ALPHA,				///< its alpha
	NORMAL,				///< through a Normal Map node, as data
	DISPLACEMENT	///< through a Displacement node, as data
} MAXON_ENUM_LIST(PICTUREUSE);

/// What a picture would be for in the input @p row of a node. False: it takes none.
maxon::Bool FindPictureUse(const PanelNode& node, const PanelRow& row, PICTUREUSE& use);

/// Where dropped pictures go: into a node, into the wire of an input, or neither (new nodes by themselves).
struct PictureTarget
{
	maxon::Int node = NOTOK;				///< the node whose picture the first one replaces
	RowRef input;										///< the input the first one's node is wired to
};

/// Which part of a change of a value this is.
enum class VALUESTEP
{
	WHOLE = 0,		///< all of it
	FIRST,				///< a drag's first value
	NEXT					///< a further one
} MAXON_ENUM_LIST(VALUESTEP);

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

	/// Changes places and wires, and deletes nodes.
	virtual maxon::Result<void> Apply(const PanelGraph& graph, const GraphEdit& edit) = 0;

	/// Stores the value of a row as it is in @p graph. The steps of one drag are one undo step.
	virtual maxon::Result<void> SetValue(const PanelGraph& graph, const RowRef& row, VALUESTEP step) = 0;

	/// Ends a drag that began with VALUESTEP::FIRST without a change: the value from before is back.
	virtual maxon::Result<void> CancelValue() = 0;

	/// Does what the button in @p row says. The node may have other rows afterwards.
	virtual maxon::Result<void> PressButton(const PanelGraph& graph, const RowRef& row) = 0;

	/// Stores the size of @p nodes and which of their sections are open, as they are in @p graph.
	virtual maxon::Result<void> StoreDisplay(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes) = 0;

	/// Stores the width of @p nodes and where they are, as they are in @p graph: one undo step. (Dragged at its left edge a node moves too.)
	virtual maxon::Result<void> StoreWidth(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes) = 0;

	/// Shows the node alone, or with NOTOK the whole graph again.
	virtual maxon::Result<void> SetSolo(const PanelGraph& graph, maxon::Int node) = 0;

	/// The kinds of node AddNode() can add: all, or with @p match those with a socket that a wire from this kind of
	/// socket fits (@p side: the side the wire's loose end looks for).
	virtual maxon::Result<void> GetAddable(const SOCKET* match, ROWSIDE side, maxon::BaseArray<AddableNode>& nodes) const = 0;

	/// Adds a node at (@p x, @p y). With @p wireFrom, a row of @p graph, the first fitting socket of the new node is wired to it, and
	/// @p remove is taken out: all one step. @p made gets the new node's key.
	virtual maxon::Result<void> AddNode(const PanelGraph& graph, const maxon::String& id, maxon::Float x, maxon::Float y, const RowRef& wireFrom, const maxon::BaseArray<PanelWire>& remove, NodeKeys& made) = 0;

	/// Copies @p nodes with the wires among them, (@p dx, @p dy) beside the originals. A wire that comes in from another
	/// node comes to the copy too; one that goes out does not: the input at its end takes only one.
	virtual maxon::Result<void> Duplicate(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes, maxon::Float dx, maxon::Float dy, NodeKeys& made) = 0;

	/// Puts @p nodes into a new folder, or the nodes of a folder back beside it.
	virtual maxon::Result<void> MakeFolder(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes, NodeKeys& made) = 0;
	virtual maxon::Result<void> DissolveFolder(const PanelGraph& graph, maxon::Int node, NodeKeys& made) = 0;

	/// Goes into a folder, or out of the open ones but for the outermost @p depth (0: to the top). No edit: the next Load() reads the graph
	/// there.
	virtual void Enter(const PanelGraph& graph, maxon::Int node) = 0;
	virtual void Leave(maxon::Int depth) = 0;

	/// Makes a node for each thing of the scene that was dropped at (@p x, @p y) and that a node can name. What cannot be
	/// made is said in the console.
	virtual maxon::Result<void> Drop(const PanelGraph& graph, const cinema::AtomArray& things, maxon::Float x, maxon::Float y, NodeKeys& made) = 0;

	/// The same for files: a picture makes a node that reads it, but for the first one if @p target says so. What is no picture is said in the
	/// console. @p places: for the new nodes, as many as files; the first of them for a node between the picture and the input, if one is
	/// needed, one column further right.
	virtual maxon::Result<void> DropFiles(const PanelGraph& graph, const maxon::BaseArray<maxon::Url>& files, const PictureTarget& target, const maxon::BaseArray<maxon::Vector2d>& places, NodeKeys& made) = 0;
};

} // namespace cyclesrender

#endif // CYCLESRENDER_GRAPH_MODEL_H__
