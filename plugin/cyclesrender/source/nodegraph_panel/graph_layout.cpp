// SPDX-License-Identifier: Apache-2.0
// The geometry of nodes and wires (graph_layout.h).

#include "c4d.h"

#include "graph_layout.h"

namespace cyclesrender
{

// The shortest way a wire goes level at its ends, and the straight pieces it is taken as for a distance.
static const maxon::Float WIRE_HANDLE = 30.0;
static const maxon::Int WIRE_PIECES = 24;

// The size of a checkbox and a swatch, and their distance to the row's right edge.
static const maxon::Float CHECKBOX = 18.0;
static const maxon::Float SWATCH_WIDTH = 40.0;
static const maxon::Float SWATCH_HEIGHT = 15.0;
static const maxon::Float CONTROL_MARGIN = 14.0;

void UnitRect::Add(const UnitRect& other)
{
	x1 = maxon::Min(x1, other.x1);
	y1 = maxon::Min(y1, other.y1);
	x2 = maxon::Max(x2, other.x2);
	y2 = maxon::Max(y2, other.y2);
}

maxon::Result<void> LayoutNode(const PanelNode& node, NodeLayout& layout)
{
	iferr_scope;
	const maxon::Int count = node.rows.GetCount();
	layout.rows.Resize(count) iferr_return;
	layout.shown.Resize(count) iferr_return;
	layout.sections.Resize(node.sections.GetCount()) iferr_return;
	maxon::Float y = NODE_BAR + NODE_PADDING;
	maxon::Int section = NOTOK;
	for (maxon::Int i = 0; i < count; ++i)
	{
		const PanelRow& row = node.rows[i];
		if (row.section != NOTOK && row.section != section)
		{
			section = row.section;
			layout.sections[section] = y;
			y += NODE_SECTION;
		}
		// A gap where the outputs end and the inputs begin.
		else if (i > 0 && row.section == NOTOK && row.side != node.rows[i - 1].side)
		{
			y += NODE_GAP;
		}
		layout.shown[i] = row.section == NOTOK || node.sections[row.section].open;
		layout.rows[i] = layout.shown[i] ? y : layout.sections[row.section];
		if (layout.shown[i])
			y += NODE_PITCH;
	}
	layout.height = y + NODE_PADDING - (NODE_PITCH - NODE_ROW);
	return maxon::OK;
}

UnitRect GetNodeRect(const PanelNode& node, const NodeLayout& layout)
{
	return { node.x, node.y, node.x + NODE_WIDTH, node.y + layout.height };
}

UnitRect GetRowRect(const PanelNode& node, const NodeLayout& layout, maxon::Int row)
{
	const maxon::Float y = node.y + layout.rows[row];
	return { node.x, y, node.x + NODE_WIDTH, y + NODE_ROW };
}

UnitRect GetSectionRect(const PanelNode& node, const NodeLayout& layout, maxon::Int section)
{
	const maxon::Float y = node.y + layout.sections[section];
	return { node.x, y, node.x + NODE_WIDTH, y + NODE_SECTION };
}

UnitRect GetControlRect(const PanelNode& node, const NodeLayout& layout, maxon::Int row)
{
	const PanelRow& entry = node.rows[row];
	const UnitRect box = GetRowRect(node, layout, row);
	const maxon::Float middle = (box.y1 + box.y2) * 0.5;
	switch (entry.control)
	{
		case CONTROL::OPTION: return { box.x1 + NODE_FIELD_LEFT, box.y1, box.x1 + NODE_FIELD_LEFT + NODE_FIELD_WIDTH, box.y2 };
		case CONTROL::SWITCH: return { box.x2 - CONTROL_MARGIN - CHECKBOX, middle - CHECKBOX * 0.5, box.x2 - CONTROL_MARGIN, middle + CHECKBOX * 0.5 };
		case CONTROL::COLOR: return { box.x2 - CONTROL_MARGIN - SWATCH_WIDTH, middle - SWATCH_HEIGHT * 0.5, box.x2 - CONTROL_MARGIN, middle + SWATCH_HEIGHT * 0.5 };
		default: return UnitRect();
	}
}

maxon::Vector2d GetSocketPoint(const PanelNode& node, const NodeLayout& layout, maxon::Int row)
{
	const maxon::Float height = layout.shown[row] ? NODE_ROW : NODE_SECTION;
	return maxon::Vector2d(node.rows[row].side == ROWSIDE::OUTPUT ? node.x + NODE_WIDTH : node.x, node.y + layout.rows[row] + height * 0.5);
}

WireCurve::WireCurve(const maxon::Vector2d& from, const maxon::Vector2d& to) : a(from), b(to)
{
	const maxon::Float handle = maxon::Max(WIRE_HANDLE, maxon::Abs(to.x - from.x) * 0.5);
	c1 = maxon::Vector2d(from.x + handle, from.y);
	c2 = maxon::Vector2d(to.x - handle, to.y);
}

maxon::Vector2d WireCurve::Get(maxon::Float t) const
{
	const maxon::Float u = 1.0 - t;
	return a * (u * u * u) + c1 * (3.0 * u * u * t) + c2 * (3.0 * u * t * t) + b * (t * t * t);
}

UnitRect WireCurve::GetBounds() const
{
	// (A Bezier lies inside the hull of its points.)
	return { maxon::Min(a.x, c2.x), maxon::Min(a.y, b.y), maxon::Max(b.x, c1.x), maxon::Max(a.y, b.y) };
}

maxon::Float WireCurve::GetDistance(maxon::Float x, maxon::Float y) const
{
	const maxon::Vector2d point(x, y);
	maxon::Float nearest = maxon::LIMIT<maxon::Float>::MAX;
	maxon::Vector2d start = a;
	for (maxon::Int i = 1; i <= WIRE_PIECES; ++i)
	{
		const maxon::Vector2d end = Get(maxon::Float(i) / maxon::Float(WIRE_PIECES));
		const maxon::Vector2d along = end - start;
		const maxon::Float length = Dot(along, along);
		const maxon::Float t = length > 0.0 ? maxon::Clamp01(Dot(point - start, along) / length) : 0.0;
		nearest = maxon::Min(nearest, (point - (start + along * t)).GetLength());
		start = end;
	}
	return nearest;
}

} // namespace cyclesrender
