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
static const maxon::Float CHECKBOX = 14.0;
static const maxon::Float CHECKBOX_AROUND = 5.0;
static const maxon::Float SWATCH_WIDTH = 40.0;
static const maxon::Float SWATCH_HEIGHT = 15.0;

void UnitRect::Add(const UnitRect& other)
{
	x1 = maxon::Min(x1, other.x1);
	y1 = maxon::Min(y1, other.y1);
	x2 = maxon::Max(x2, other.x2);
	y2 = maxon::Max(y2, other.y2);
}

// A row that does not show has its wires at the node's edge beside the bar (a small node: all of them there).
static const maxon::Float HIDDEN_SOCKET = NODE_BAR + NODE_SMALL * 0.5;

// A setting that is a field of its own, without the box of a row around it.
static maxon::Bool IsField(const PanelRow& row)
{
	return row.side == ROWSIDE::SETTING && (row.control == CONTROL::OPTION || row.control == CONTROL::TEXT || row.control == CONTROL::BUTTON);
}

maxon::Result<void> LayoutNode(const PanelNode& node, NodeLayout& layout)
{
	iferr_scope;
	const maxon::Int count = node.rows.GetCount();
	layout.rows.Resize(count) iferr_return;
	layout.shown.Resize(count) iferr_return;
	layout.sockets.Resize(count) iferr_return;
	layout.sections.Resize(node.sections.GetCount()) iferr_return;
	for (maxon::Float& section : layout.sections)
		section = -1.0;
	maxon::Float y = NODE_BAR + NODE_PADDING;
	maxon::Int section = NOTOK;
	maxon::Int last = NOTOK;		// the row above
	for (maxon::Int i = 0; i < count; ++i)
	{
		const PanelRow& row = node.rows[i];
		maxon::Bool shown = node.size == NODESIZE::WIRED ? row.wired : node.size == NODESIZE::FULL;
		if (node.size == NODESIZE::FULL && row.section != NOTOK && row.section != section)
		{
			section = row.section;
			layout.sections[section] = y;
			y += NODE_SECTION;
		}
		// A gap where the outputs end and the inputs begin.
		else if (shown && last != NOTOK && (row.section == NOTOK || node.size == NODESIZE::WIRED) && row.side != node.rows[last].side)
		{
			y += NODE_GAP;
		}
		else if (shown && last != NOTOK && layout.shown[last] && IsField(row) && !IsField(node.rows[last]))
		{
			y += NODE_FIELD_GAP;
		}
		if (node.size == NODESIZE::FULL && row.section != NOTOK)
			shown = node.sections[row.section].open;
		layout.shown[i] = shown;
		layout.rows[i] = y;
		layout.sockets[i] = shown ? y + NODE_ROW * 0.5 : node.size == NODESIZE::FULL ? layout.sections[row.section] + NODE_SECTION * 0.5 : HIDDEN_SOCKET;
		if (node.size == NODESIZE::FULL || shown)
			last = i;
		if (shown)
			y += NODE_PITCH;
	}
	layout.height = last == NOTOK ? NODE_BAR + NODE_SMALL : y + NODE_PADDING - (NODE_PITCH - NODE_ROW);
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
		case CONTROL::OPTION:
			// (Of an input, which a script's node has: beside its name.)
			if (entry.side == ROWSIDE::INPUT)
				return { box.x1 + NODE_WIDTH * INPUT_FIELD, box.y1 + 2.0, box.x2 - NODE_MARGIN, box.y2 - 2.0 };
			return { box.x1 + NODE_FIELD_LEFT, box.y1, box.x1 + NODE_FIELD_LEFT + NODE_FIELD_WIDTH, box.y2 };
		case CONTROL::BUTTON: return { box.x1 + NODE_FIELD_LEFT, box.y1, box.x1 + NODE_FIELD_LEFT + NODE_FIELD_WIDTH, box.y2 };
		case CONTROL::SWITCH: return { box.x2 - NODE_MARGIN - CHECKBOX, middle - CHECKBOX * 0.5, box.x2 - NODE_MARGIN, middle + CHECKBOX * 0.5 };
		case CONTROL::COLOR: return { box.x2 - NODE_MARGIN - SWATCH_WIDTH, middle - SWATCH_HEIGHT * 0.5, box.x2 - NODE_MARGIN, middle + SWATCH_HEIGHT * 0.5 };
		default: return UnitRect();
	}
}

UnitRect GetControlHitRect(const PanelNode& node, const NodeLayout& layout, maxon::Int row)
{
	const UnitRect box = GetControlRect(node, layout, row);
	const maxon::Float around = node.rows[row].control == CONTROL::SWITCH ? CHECKBOX_AROUND : 0.0;
	return { box.x1 - around, box.y1 - around, box.x2 + around, box.y2 + around };
}

UnitRect GetComponentRect(const PanelNode& node, const NodeLayout& layout, maxon::Int row, maxon::Int index)
{
	const UnitRect box = GetRowRect(node, layout, row);
	const maxon::Float width = (NODE_WIDTH - NODE_MARGIN * 0.5 - NODE_VECTOR_LEFT) / 3.0;
	const maxon::Float x = box.x1 + NODE_VECTOR_LEFT + maxon::Float(index) * width;
	return { x, box.y1, x + width, box.y2 };
}

maxon::Vector2d GetSocketPoint(const PanelNode& node, const NodeLayout& layout, maxon::Int row)
{
	return maxon::Vector2d(node.rows[row].side == ROWSIDE::OUTPUT ? node.x + NODE_WIDTH : node.x, node.y + layout.sockets[row]);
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

maxon::Bool WireCurve::Crosses(const UnitRect& rect) const
{
	if (!GetBounds().Touches(rect))
		return false;
	maxon::Vector2d start = a;
	for (maxon::Int i = 1; i <= WIRE_PIECES; ++i)
	{
		const maxon::Vector2d end = Get(maxon::Float(i) / maxon::Float(WIRE_PIECES));
		// The part of the straight piece that lies between the left and the right edge, then between the upper and the lower one.
		maxon::Float from = 0.0;
		maxon::Float to = 1.0;
		for (maxon::Int axis = 0; axis < 2; ++axis)
		{
			const maxon::Float at = axis ? start.y : start.x;
			const maxon::Float way = (axis ? end.y : end.x) - at;
			const maxon::Float low = axis ? rect.y1 : rect.x1;
			const maxon::Float high = axis ? rect.y2 : rect.x2;
			if (maxon::Abs(way) < 0.000001)
			{
				if (at < low || at > high)
					to = -1.0;
				continue;
			}
			const maxon::Float t1 = (low - at) / way;
			const maxon::Float t2 = (high - at) / way;
			from = maxon::Max(from, maxon::Min(t1, t2));
			to = maxon::Min(to, maxon::Max(t1, t2));
		}
		if (from <= to)
			return true;
		start = end;
	}
	return false;
}

} // namespace cyclesrender
