// SPDX-License-Identifier: Apache-2.0
// The canvas of the node graph panel (graph_canvas.h): the graph it shows, the view, the selection, the hit test, and the events, which
// hand on to graph_gestures.cpp and graph_commands.cpp.

#include "c4d.h"
#include "c4d_gui.h"

#include "graph_canvas.h"

namespace cyclesrender
{

// How near a wire the mouse has to be, in pixels.
static const maxon::Float WIRE_REACH = 7.0;
// How far a socket's tab takes a click outside and inside the node, in pixels.
static const maxon::Float TAB_OUTSIDE = 12.0;
static const maxon::Float TAB_INSIDE = 6.0;
// How far from a node's edge a press takes hold of it, in pixels, outside and inside (there never more than this share of the node).
static const maxon::Float EDGE_OUTSIDE = 5.0;
static const maxon::Float EDGE_INSIDE = 4.0;
static const maxon::Float EDGE_SHARE = 0.08;
// The title strip's least height and the buttons above it, in pixels.
static const maxon::Float STRIP_LEAST = 16.0;
static const cinema::Int32 HEADER_HEIGHT = 40;
static const cinema::Int32 BUTTON_WIDTH = 30;
static const cinema::Int32 BUTTON_HEIGHT = 28;
static const cinema::Int32 BUTTON_GAP = 4;
// How far around the title and the buttons a node still counts as the one under the mouse, in pixels.
static const cinema::Int32 HOVER_MARGIN = 14;

// ---- The graph -------------------------------------------------------------------------------------------------------

void GraphCanvas::SetSource(GraphSource* source, const maxon::String& message)
{
	DeleteObj(_source);
	_source = source;
	_message = message;
	_graph = PanelGraph();
	_layouts.Reset();
	ClearSelection();
	_hover = Hit();
	_drop = PictureTarget();
	_frameNext = true;
	Refresh(true);
	Redraw();
}

void GraphCanvas::Refresh(maxon::Bool always)
{
	if (!_source || _dragging || (!always && !_source->HasChanged()))
		return;
	iferr (LoadGraph())
	{
		ApplicationOutput("Cycles Render: the node graph panel could not read the graph. @", err);
		_graph = PanelGraph();
		_layouts.Reset();
		ClearSelection();
	}
	_hover = Hit();
	Redraw();
}

maxon::Result<void> GraphCanvas::LoadGraph()
{
	iferr_scope;
	// The selection by what outlives the load.
	maxon::BaseArray<maxon::String> nodes;
	for (const maxon::Int node : _selected)
	{
		nodes.Append(_graph.nodes[node].key) iferr_return;
	}
	maxon::BaseArray<maxon::Tuple<maxon::String, maxon::String>> rows;
	for (const RowRef& row : _selectedRows)
	{
		rows.Append(maxon::Tuple<maxon::String, maxon::String>(_graph.nodes[row.node].key, _graph.GetRow(row).id)) iferr_return;
	}
	_selected.Reset();
	_selectedRows.Reset();
	_drop = PictureTarget();

	PanelGraph graph;
	_source->Load(graph) iferr_return;
	_graph = std::move(graph);
	LayoutAll() iferr_return;

	for (const maxon::String& key : nodes)
	{
		const maxon::Int node = _graph.FindNode(key);
		if (node != NOTOK)
		{
			_selected.Append(node) iferr_return;
		}
	}
	for (const maxon::Tuple<maxon::String, maxon::String>& entry : rows)
	{
		const RowRef ref = FindRow(entry.first, entry.second);
		if (ref.IsValid())
		{
			_selectedRows.Append(ref) iferr_return;
		}
	}
	return maxon::OK;
}

RowRef GraphCanvas::FindRow(const maxon::String& node, const maxon::String& row) const
{
	const maxon::Int index = _graph.FindNode(node);
	for (maxon::Int i = 0; index != NOTOK && i < _graph.nodes[index].rows.GetCount(); ++i)
	{
		if (_graph.nodes[index].rows[i].id == row)
			return { index, i };
	}
	return RowRef();
}

maxon::Result<void> GraphCanvas::LayoutAll()
{
	iferr_scope;
	_layouts.Resize(_graph.nodes.GetCount()) iferr_return;
	for (maxon::Int i = 0; i < _graph.nodes.GetCount(); ++i)
	{
		LayoutNode(_graph.nodes[i], _layouts[i]) iferr_return;
	}
	return maxon::OK;
}

// After an edit: what the graph is now, whether it was refused or not.
void GraphCanvas::Edited(const maxon::Result<void>& result, const maxon::Char* what, const NodeKeys* made)
{
	if (result == maxon::FAILED)
	{
		ApplicationOutput("Cycles Render: node graph: @ failed. @", maxon::String(what), result.GetError());
		cinema::StatusSetText(FormatString("Cycles Render: @ failed.", maxon::String(what)));
	}
	// The gesture has done its work: Refresh() waits only for one that goes on.
	_dragging = false;
	Refresh(true);
	if (result == maxon::FAILED || !made || made->IsEmpty())
		return;
	ClearSelection();
	for (const maxon::String& key : *made)
	{
		const maxon::Int node = _graph.FindNode(key);
		if (node != NOTOK)
			_selected.Append(node) iferr_ignore("Out of memory: it is not selected.");
	}
}

void GraphCanvas::SetPreview(const cinema::BaseBitmap* picture)
{
	cinema::BaseBitmap::Free(_preview);
	if (!picture || picture->GetBw() < 1)
		return;
	_preview = picture->GetClone();
	if (!_preview)
		return;
	// Only a circle of it shows.
	cinema::BaseBitmap* const alpha = _preview->AddChannel(true, true);
	const cinema::Int32 size = _preview->GetBw();
	const maxon::Float middle = maxon::Float(size - 1) * 0.5;
	for (cinema::Int32 y = 0; alpha && y < _preview->GetBh(); ++y)
	{
		for (cinema::Int32 x = 0; x < size; ++x)
		{
			const maxon::Float distance = maxon::Vector2d(maxon::Float(x) - middle, maxon::Float(y) - middle).GetLength();
			_preview->SetAlphaPixel(alpha, x, y, cinema::Int32(maxon::Clamp01(middle - distance) * 255.0));
		}
	}
	Redraw();
}

// ---- The view --------------------------------------------------------------------------------------------------------

UnitRect GraphCanvas::GetExtent() const
{
	UnitRect extent;
	for (maxon::Int i = 0; i < _graph.nodes.GetCount(); ++i)
	{
		UnitRect rect = GetNodeRect(_graph.nodes[i], _layouts[i]);
		rect.y1 -= NODE_TITLE;
		if (i == 0)
			extent = rect;
		else
			extent.Add(rect);
	}
	return extent;
}

void GraphCanvas::SetView(maxon::Float zoom, maxon::Float x, maxon::Float y)
{
	_frameNext = false;
	_zoom = maxon::ClampValue(zoom, ZOOM_MINIMUM, ZOOM_MAXIMUM);
	_panX = maxon::Float(GetWidth()) * 0.5 - x * _zoom;
	_panY = maxon::Float(GetHeight()) * 0.5 - y * _zoom;
}

void GraphCanvas::Frame()
{
	if (_graph.nodes.IsEmpty())
		return;
	UnitRect rect = GetExtent();
	if (_selected.GetCount() > 1)
	{
		rect = GetNodeRect(_graph.nodes[_selected[0]], _layouts[_selected[0]]);
		for (const maxon::Int node : _selected)
			rect.Add(GetNodeRect(_graph.nodes[node], _layouts[node]));
	}
	const maxon::Float width = maxon::Max(maxon::Float(GetWidth()) - 120.0, 50.0);
	const maxon::Float height = maxon::Max(maxon::Float(GetHeight()) - 90.0, 50.0);
	SetView(maxon::Min(maxon::Min(width / (rect.x2 - rect.x1), height / (rect.y2 - rect.y1)), 1.0), (rect.x1 + rect.x2) * 0.5, (rect.y1 + rect.y2) * 0.5);
	Redraw();
}

void GraphCanvas::SetMinimap(maxon::Bool shown)
{
	_minimap = shown;
	Redraw();
}

void GraphCanvas::ZoomAbout(maxon::Float factor, maxon::Float x, maxon::Float y)
{
	const maxon::Float zoom = maxon::ClampValue(_zoom * factor, ZOOM_MINIMUM, ZOOM_MAXIMUM);
	const maxon::Float change = zoom / _zoom;
	_panX = x - (x - _panX) * change;
	_panY = y - (y - _panY) * change;
	_zoom = zoom;
}

// ---- The selection ---------------------------------------------------------------------------------------------------

maxon::Bool GraphCanvas::IsSelected(maxon::Int node) const
{
	for (const maxon::Int selected : _selected)
	{
		if (selected == node)
			return true;
	}
	return false;
}

maxon::Bool GraphCanvas::IsDragged(maxon::Int node) const
{
	if (!_move.active || _move.copying)
		return false;
	for (const maxon::Int dragged : _move.nodes)
	{
		if (dragged == node)
			return true;
	}
	return false;
}

maxon::Bool GraphCanvas::IsRowSelected(const RowRef& row) const
{
	for (const RowRef& selected : _selectedRows)
	{
		if (selected == row)
			return true;
	}
	return false;
}

// Puts @p entry at the end of @p list, or with @p toggle takes it out when it is there; without, it becomes the only one.
template <typename T> static void Choose(maxon::BaseArray<T>& list, const T& entry, maxon::Bool toggle)
{
	if (!toggle)
		list.Reset();
	for (maxon::Int i = 0; i < list.GetCount(); ++i)
	{
		if (list[i] == entry)
		{
			list.Erase(i) iferr_ignore("An array is only made shorter.");
			return;
		}
	}
	list.Append(entry) iferr_ignore("Out of memory: it is not selected.");
}

void GraphCanvas::ClearSelection()
{
	_selected.Reset();
	_selectedRows.Reset();
}

void GraphCanvas::SelectNode(maxon::Int node, cinema::Int32 qualifier)
{
	const maxon::Bool toggle = (qualifier & (cinema::QSHIFT | cinema::QCTRL)) != 0;
	if (!toggle)
		_selectedRows.Reset();
	Choose(_selected, node, toggle);
}

void GraphCanvas::SelectRow(const RowRef& row, cinema::Int32 qualifier)
{
	if (_graph.GetRow(row).fresh)
		return;
	const maxon::Bool toggle = (qualifier & (cinema::QSHIFT | cinema::QCTRL)) != 0;
	Choose(_selectedRows, row, toggle);
	// The nodes of the selected rows are the selected nodes.
	_selected.Reset();
	for (const RowRef& selected : _selectedRows)
	{
		if (!IsSelected(selected.node))
			_selected.Append(selected.node) iferr_ignore("Out of memory: it is not selected.");
	}
}

void GraphCanvas::SelectBand(const UnitRect& band, cinema::Int32 qualifier)
{
	const maxon::Bool toggle = (qualifier & (cinema::QSHIFT | cinema::QCTRL)) != 0;
	maxon::BaseArray<maxon::Int> found;
	for (maxon::Int i = 0; i < _graph.nodes.GetCount(); ++i)
	{
		if (!GetNodeRect(_graph.nodes[i], _layouts[i]).Touches(band))
			continue;
		found.Append(i) iferr_ignore("Out of memory: it is not selected.");
		// From left to right, then downwards: wires are made in the order of the selection.
		for (maxon::Int k = found.GetCount() - 1; k > 0; --k)
		{
			const PanelNode& a = _graph.nodes[found[k - 1]];
			const PanelNode& b = _graph.nodes[found[k]];
			if (a.x < b.x || (a.x == b.x && a.y <= b.y))
				break;
			std::swap(found[k - 1], found[k]);
		}
	}
	if (!toggle)
		ClearSelection();
	for (const maxon::Int node : found)
		Choose(_selected, node, true);
}

// ---- The hit test ----------------------------------------------------------------------------------------------------

WidgetRect GraphCanvas::GetButtonRect(maxon::Int node, maxon::Int button) const
{
	const PanelNode& entry = _graph.nodes[node];
	const cinema::Int32 x = cinema::Int32(ToX(entry.x)) + cinema::Int32(button) * (BUTTON_WIDTH + BUTTON_GAP);
	const cinema::Int32 y = cinema::Int32(ToY(entry.y) - maxon::Max(NODE_TITLE * _zoom, STRIP_LEAST));
	return { x, y - BUTTON_HEIGHT, x + BUTTON_WIDTH, y };
}

WidgetRect GraphCanvas::GetHoverRect(maxon::Int node) const
{
	const WidgetRect box = ToPixels(GetNodeRect(_graph.nodes[node], _layouts[node]));
	const WidgetRect last = GetButtonRect(node, GetButtonCount(node) - 1);
	return { box.x1 - HOVER_MARGIN, last.y1 - HOVER_MARGIN, maxon::Max(box.x2, last.x2) + HOVER_MARGIN, box.y1 + 1 };
}

maxon::Bool GraphCanvas::HasButtons(maxon::Int node) const
{
	if (_graph.nodes[node].border)
		return false;
	return _graph.nodes[node].solo || IsSelected(node) || (_hover.at.node == node && _hover.part != PART::BOARD && _hover.part != PART::WIRE);
}

GraphCanvas::Hit GraphCanvas::FindNodeHit(maxon::Int index, maxon::Float x, maxon::Float y) const
{
	const PanelNode& node = _graph.nodes[index];
	const NodeLayout& layout = _layouts[index];
	const maxon::Float ux = FromX(x);
	const maxon::Float uy = FromY(y);
	const UnitRect box = GetNodeRect(node, layout);
	const maxon::Float outside = TAB_OUTSIDE / _zoom;
	Hit hit;
	if (!UnitRect{ box.x1 - outside, box.y1 - maxon::Max(NODE_TITLE, STRIP_LEAST / _zoom), box.x2 + outside, box.y2 }.Contains(ux, uy))
		return hit;
	const maxon::Bool inside = ux >= box.x1 && ux < box.x2;
	const maxon::Float tab = maxon::Max(NODE_TAB, TAB_INSIDE / _zoom);
	// The left or the right edge, to drag it: wherever no tab is on it. (A row has one on one side at most.)
	const maxon::Float in = maxon::Min(EDGE_INSIDE / _zoom, node.width * EDGE_SHARE);
	const maxon::Float out = EDGE_OUTSIDE / _zoom;
	const maxon::Int edge = ux >= box.x1 - out && ux < box.x1 + in ? -1 : ux >= box.x2 - in && ux < box.x2 + out ? 1 : 0;
	hit.at.node = index;
	if (node.size == NODESIZE::SMALL && uy >= box.y1 && (ux < box.x1 + tab || ux >= box.x2 - tab))
	{
		// All inputs in one spot at the left, all outputs at the right.
		hit.at = FindHiddenRow(index, ux < box.x1 + tab ? ROWSIDE::INPUT : ROWSIDE::OUTPUT);
		hit.part = PART::TAB;
		if (hit.at.IsValid())
			return hit;
		hit.at.node = index;
	}
	for (maxon::Int row = 0; row < node.rows.GetCount(); ++row)
	{
		if (!layout.shown[row])
			continue;
		// The row's box and half the space around it, so that no gap between two rows is dead.
		const UnitRect rect = GetRowRect(node, layout, row);
		const maxon::Float space = (NODE_PITCH - NODE_ROW) * 0.5;
		if (uy < rect.y1 - space || uy >= rect.y2 + space)
			continue;
		hit.at.row = row;
		const ROWSIDE side = node.rows[row].side;
		if ((side == ROWSIDE::INPUT && ux >= box.x1 - outside && ux < box.x1 + tab) || (side == ROWSIDE::OUTPUT && ux >= box.x2 - tab && ux < box.x2 + outside))
			hit.part = PART::TAB;
		else if (edge)
			hit.part = PART::EDGE;
		else if (!inside)
			return Hit();
		else if (GetControlHitRect(node, layout, row).Contains(ux, uy) && side != ROWSIDE::OUTPUT && !node.rows[row].wired)
			hit.part = PART::CONTROL;
		else
			hit.part = PART::ROW;
		if (hit.part == PART::ROW && node.rows[row].control == CONTROL::VECTOR && ShowsValue(node.rows[row]) && ux >= GetComponentRect(node, layout, row, 0).x1)
			hit.component = FindComponent(hit.at, x);
		if (hit.part == PART::EDGE)
			hit.edge = edge;
		return hit;
	}
	if (edge)
	{
		hit.part = PART::EDGE;
		hit.edge = edge;
		return hit;
	}
	if (!inside)
		return Hit();
	hit.part = PART::NODE;
	for (maxon::Int section = 0; section < node.sections.GetCount(); ++section)
	{
		if (layout.sections[section] >= 0.0 && GetSectionRect(node, layout, section).Contains(ux, uy))
		{
			hit.part = PART::SECTION;
			hit.section = section;
		}
	}
	return hit;
}

RowRef GraphCanvas::FindHiddenRow(maxon::Int node, ROWSIDE side) const
{
	RowRef first;
	for (maxon::Int row = 0; row < _graph.nodes[node].rows.GetCount(); ++row)
	{
		const PanelRow& entry = _graph.nodes[node].rows[row];
		if (entry.side != side)
			continue;
		if (entry.wired)
			return { node, row };
		if (!first.IsValid())
			first = { node, row };
	}
	return first;
}

WireCurve GraphCanvas::GetCurve(const PanelWire& wire) const
{
	return WireCurve(GetSocketPoint(_graph.nodes[wire.from.node], _layouts[wire.from.node], wire.from.row),
		GetSocketPoint(_graph.nodes[wire.to.node], _layouts[wire.to.node], wire.to.row));
}

maxon::Int GraphCanvas::FindWire(maxon::Float x, maxon::Float y) const
{
	const maxon::Float ux = FromX(x);
	const maxon::Float uy = FromY(y);
	const maxon::Float reach = maxon::Max(WIRE_REACH / _zoom, 4.0);
	maxon::Float nearest = reach;
	maxon::Int found = NOTOK;
	for (maxon::Int i = 0; i < _graph.wires.GetCount(); ++i)
	{
		const WireCurve curve = GetCurve(_graph.wires[i]);
		const UnitRect bounds = curve.GetBounds();
		if (!UnitRect{ bounds.x1 - reach, bounds.y1 - reach, bounds.x2 + reach, bounds.y2 + reach }.Contains(ux, uy))
			continue;
		const maxon::Float distance = curve.GetDistance(ux, uy);
		if (distance < nearest)
		{
			nearest = distance;
			found = i;
		}
	}
	return found;
}

GraphCanvas::Hit GraphCanvas::FindHit(maxon::Float x, maxon::Float y) const
{
	Hit hit;
	if (!_source)
		return hit;
	if (_minimap && _graph.nodes.IsPopulated() && GetMinimapRect().Contains(cinema::Int32(x), cinema::Int32(y)))
	{
		hit.part = PART::MINIMAP;
		return hit;
	}
	for (maxon::Int crumb = 0; _graph.folders.IsPopulated() && y < maxon::Float(HEADER_HEIGHT) && crumb <= _graph.folders.GetCount(); ++crumb)
	{
		if (!GetCrumb(crumb).Contains(cinema::Int32(x), cinema::Int32(y)))
			continue;
		hit.part = PART::HEADER;
		hit.section = crumb;
		return hit;
	}
	for (maxon::Int node = 0; node < _graph.nodes.GetCount(); ++node)
	{
		for (maxon::Int button = 0; HasButtons(node) && button < GetButtonCount(node); ++button)
		{
			if (!GetButtonRect(node, button).Contains(cinema::Int32(x), cinema::Int32(y)))
				continue;
			hit.part = button == 0 ? PART::SOLO : button == 1 ? PART::SIZE : PART::ENTER;
			hit.at.node = node;
			return hit;
		}
	}
	// The nodes from the top down: the selected ones lie above the others.
	for (maxon::Int pass = 0; pass < 2; ++pass)
	{
		for (maxon::Int i = _graph.nodes.GetCount() - 1; i >= 0; --i)
		{
			if (IsSelected(i) != (pass == 0))
				continue;
			hit = FindNodeHit(i, x, y);
			if (hit.part != PART::BOARD)
				return hit;
		}
	}
	hit = Hit();
	hit.wire = FindWire(x, y);
	if (hit.wire != NOTOK)
		hit.part = PART::WIRE;
	return hit;
}

void GraphCanvas::SetHover(const Hit& hit)
{
	if (hit == _hover && hit.wire == _hover.wire)
		return;
	_hover = hit;
	Redraw();
}

void GraphCanvas::Hover(cinema::Int32 x, cinema::Int32 y)
{
	Hit hit = FindHit(x, y);
	// On the way up to its buttons a node stays the one under the mouse, whatever else lies there but another's buttons.
	const maxon::Int node = _hover.at.node;
	if (node != NOTOK && node < _graph.nodes.GetCount() && hit.at.node != node && !IsButton(hit.part) && !_graph.nodes[node].border && GetHoverRect(node).Contains(x, y))
	{
		hit = Hit();
		hit.part = PART::NODE;
		hit.at.node = node;
	}
	SetHover(hit);
}

void GraphCanvas::GetPlace(PLACE place, const RowRef& row, cinema::Int32& x, cinema::Int32& y) const
{
	const PanelNode& node = _graph.nodes[row.node];
	const NodeLayout& layout = _layouts[row.node];
	UnitRect rect = { node.x, node.y - NODE_TITLE, node.x + node.width, node.y };
	if (place == PLACE::CONTROL)
		rect = GetControlRect(node, layout, row.row);
	else if (place != PLACE::TITLE)
		rect = GetRowRect(node, layout, row.row);
	if (place == PLACE::TAB)
		rect.x1 = rect.x2 = GetSocketPoint(node, layout, row.row).x;
	if (place == PLACE::SOLO || place == PLACE::SIZE || place == PLACE::ENTER)
	{
		const WidgetRect button = GetButtonRect(row.node, place == PLACE::SOLO ? 0 : place == PLACE::SIZE ? 1 : 2);
		x = (button.x1 + button.x2) / 2;
		y = (button.y1 + button.y2) / 2;
		return;
	}
	x = cinema::Int32(ToX((rect.x1 + rect.x2) * 0.5));
	y = cinema::Int32(ToY((rect.y1 + rect.y2) * 0.5));
}

void GraphCanvas::GetComponentPlace(const RowRef& row, maxon::Int component, cinema::Int32& x, cinema::Int32& y) const
{
	const UnitRect rect = GetComponentRect(_graph.nodes[row.node], _layouts[row.node], row.row, component);
	x = cinema::Int32(ToX((rect.x1 + rect.x2) * 0.5));
	y = cinema::Int32(ToY((rect.y1 + rect.y2) * 0.5));
}

// ---- Events ----------------------------------------------------------------------------------------------------------

cinema::Bool GraphCanvas::GetMinSize(cinema::Int32& w, cinema::Int32& h)
{
	w = 320;
	h = 200;
	return true;
}

void GraphCanvas::Sized(cinema::Int32 w, cinema::Int32 h)
{
	Redraw();
}

cinema::Bool GraphCanvas::InputEvent(const cinema::BaseContainer& msg)
{
	if (msg.GetInt32(cinema::BFM_INPUT_DEVICE) == cinema::BFM_INPUT_KEYBOARD)
		return HandleKey(msg);
	if (msg.GetInt32(cinema::BFM_INPUT_DEVICE) != cinema::BFM_INPUT_MOUSE)
		return false;
	CanvasPress press;
	press.channel = msg.GetInt32(cinema::BFM_INPUT_CHANNEL);
	press.qualifier = msg.GetInt32(cinema::BFM_INPUT_QUALIFIER);
	press.twice = msg.GetBool(cinema::BFM_INPUT_DOUBLECLICK);
	GetMouse(msg, press.x, press.y);
	// With the list of a drop-down open a click only closes it.
	if (_list.IsShown())
	{
		_list.Dismiss();
		if (press.channel != cinema::BFM_INPUT_MOUSEWHEEL)
			return true;
	}
	switch (press.channel)
	{
		case cinema::BFM_INPUT_MOUSEWHEEL:
			ZoomAbout(maxon::Pow(1.0015, msg.GetFloat(cinema::BFM_INPUT_VSCROLL)), press.x, press.y);
			Redraw();
			return true;
		case cinema::BFM_INPUT_MOUSELEFT:
		case cinema::BFM_INPUT_MOUSERIGHT:
		case cinema::BFM_INPUT_MOUSEMIDDLE:
			TakeFocus();
			HandlePress(press);
			return true;
		default:
			return false;
	}
}

cinema::Int32 GraphCanvas::Message(const cinema::BaseContainer& msg, cinema::BaseContainer& result)
{
	if (msg.GetId() == cinema::BFM_GETCURSORINFO && !_dragging)
	{
		cinema::Int32 x = msg.GetInt32(cinema::BFM_DRAG_SCREENX);
		cinema::Int32 y = msg.GetInt32(cinema::BFM_DRAG_SCREENY);
		Screen2Local(&x, &y);
		Hover(x, y);
		const Hit hit = _hover;
		result.SetId(cinema::BFM_GETCURSORINFO);
		result.SetInt32(cinema::RESULT_CURSOR, cinema::MOUSE_NORMAL);
		if (hit.part == PART::EDGE)
			result.SetInt32(cinema::RESULT_CURSOR, cinema::MOUSE_ARROW_H);
		if (hit.part == PART::SOLO)
			result.SetString(cinema::RESULT_BUBBLEHELP, "Solo: the material shows this node alone"_s);
		else if (hit.part == PART::SIZE)
			result.SetString(cinema::RESULT_BUBBLEHELP, "The node's size: all options, the wired ones, or small"_s);
		else if (hit.part == PART::ENTER)
			result.SetString(cinema::RESULT_BUBBLEHELP, "Open the folder"_s);
		else if (hit.part == PART::HEADER && hit.section < _graph.folders.GetCount())
			result.SetString(cinema::RESULT_BUBBLEHELP, hit.section ? "Go to this folder"_s : "Go to the top of the material"_s);
		return true;
	}
	if (msg.GetId() == cinema::BFM_DRAGRECEIVE)
		return HandleDrop(msg);
	if (msg.GetId() == cinema::BFM_CURSORINFO_REMOVE)
		SetHover(Hit());
	return WidgetArea::Message(msg, result);
}

} // namespace cyclesrender
