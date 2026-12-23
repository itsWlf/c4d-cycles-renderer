// SPDX-License-Identifier: Apache-2.0
// Where the parts of a node lie on the node graph panel's canvas, in its units (a pixel at 100 %): the one place both the
// drawing and the hit test ask, so that a part is clicked where it is drawn. And the shape of a wire.

#ifndef CYCLESRENDER_GRAPH_LAYOUT_H__
#define CYCLESRENDER_GRAPH_LAYOUT_H__

#include "c4d.h"

#include "graph_model.h"

namespace cyclesrender
{

/// The measures of the mockup, in pixels at 100 %.
static const maxon::Float NODE_WIDTH = 200.0;
static const maxon::Float NODE_BAR = 9.0;					///< the coloured bar at a node's top
static const maxon::Float NODE_ROW = 25.0;				///< a row's box; the next one follows after ROW_PITCH
static const maxon::Float NODE_PITCH = 29.0;
static const maxon::Float NODE_SECTION = 24.0;		///< a section's title
static const maxon::Float NODE_PADDING = 14.0;		///< above the first and below the last row
static const maxon::Float NODE_GAP = 14.0;				///< between the outputs, the settings and the inputs
static const maxon::Float NODE_FIELD_GAP = 7.0;		///< between a row with a box and a drop-down or text field below it, more than between two rows
static const maxon::Float NODE_TITLE = 26.0;			///< the strip above the node that holds its title
static const maxon::Float NODE_TAB = 7.0;					///< the width of a socket's tab
static const maxon::Float NODE_FIELD_LEFT = 24.0;	///< a drop-down's distance to the node's left edge
static const maxon::Float NODE_FIELD_WIDTH = 152.0;
static const maxon::Float INPUT_FIELD = 0.44;				///< where the text or the drop-down of an input begins, as a share of the width
static const maxon::Float NODE_VECTOR_LEFT = 84.0;	///< where a vector's three fields begin
static const maxon::Float NODE_MARGIN = 14.0;			///< a value's distance to the node's right edge
static const maxon::Float NODE_SMALL = 28.0;			///< the height below the bar of a node that shows no row

/// A rectangle in the canvas's units.
struct UnitRect
{
	maxon::Float x1 = 0.0;
	maxon::Float y1 = 0.0;
	maxon::Float x2 = 0.0;
	maxon::Float y2 = 0.0;

	maxon::Bool Contains(maxon::Float x, maxon::Float y) const { return x >= x1 && x < x2 && y >= y1 && y < y2; }
	/// Whether the two share an area.
	maxon::Bool Touches(const UnitRect& other) const { return x1 < other.x2 && other.x1 < x2 && y1 < other.y2 && other.y1 < y2; }
	/// Grows to hold @p other.
	void Add(const UnitRect& other);
};

/// Where a node's parts are, from its upper left corner down.
struct NodeLayout
{
	maxon::Float height = 0.0;
	maxon::BaseArray<maxon::Float> rows;					///< each row's upper edge, of one that shows
	maxon::BaseArray<maxon::Bool> shown;					///< false for a row in a closed section, or one the node's size leaves out
	maxon::BaseArray<maxon::Float> sockets;				///< where each row's wires end, down from the node's upper edge: also of one that does not show
	maxon::BaseArray<maxon::Float> sections;			///< each section's upper edge; below 0: its title does not show
};

/// Lays out @p node.
maxon::Result<void> LayoutNode(const PanelNode& node, NodeLayout& layout);

/// The rectangle of a node without its title.
UnitRect GetNodeRect(const PanelNode& node, const NodeLayout& layout);
/// The box of a row.
UnitRect GetRowRect(const PanelNode& node, const NodeLayout& layout, maxon::Int row);
/// The line a section's title is in.
UnitRect GetSectionRect(const PanelNode& node, const NodeLayout& layout, maxon::Int section);
/// The part of a row that a click changes: its checkbox, its swatch, its drop-down. Empty for the others.
UnitRect GetControlRect(const PanelNode& node, const NodeLayout& layout, maxon::Int row);
/// Where a click counts as on that part: around a checkbox a little more.
UnitRect GetControlHitRect(const PanelNode& node, const NodeLayout& layout, maxon::Int row);
/// The field of a vector's component @p index, 0 to 2: where its number is written and typed.
UnitRect GetComponentRect(const PanelNode& node, const NodeLayout& layout, maxon::Int row, maxon::Int index);
/// Where a wire touches the row's socket.
maxon::Vector2d GetSocketPoint(const PanelNode& node, const NodeLayout& layout, maxon::Int row);

/// A wire's curve: a cubic Bezier from an output (@p a) to an input (@p b), leaving and arriving level.
struct WireCurve
{
	maxon::Vector2d a;
	maxon::Vector2d c1;
	maxon::Vector2d c2;
	maxon::Vector2d b;

	WireCurve(const maxon::Vector2d& from, const maxon::Vector2d& to);
	/// The point at @p t, 0 to 1.
	maxon::Vector2d Get(maxon::Float t) const;
	/// The rectangle the curve lies in.
	UnitRect GetBounds() const;
	/// The distance of a point to the curve.
	maxon::Float GetDistance(maxon::Float x, maxon::Float y) const;
	/// Whether the curve runs through @p rect.
	maxon::Bool Crosses(const UnitRect& rect) const;
};

} // namespace cyclesrender

#endif // CYCLESRENDER_GRAPH_LAYOUT_H__
