// SPDX-License-Identifier: Apache-2.0
// The canvas of the node graph panel (graph_canvas.h): everything but the drawing. Reading order: the graph and the view,
// the selection, the hit test, the press of a button (HandlePress) and the gestures it starts, the menus, the events.

#include "c4d.h"
#include "c4d_gui.h"

#include "graph_canvas.h"

namespace cyclesrender
{

// A press becomes a drag when the mouse has gone this far, in pixels.
static const maxon::Float DRAG_THRESHOLD = 4.0;
// How near a wire the mouse has to be, and how near a row a pulled wire, in pixels.
static const maxon::Float WIRE_REACH = 7.0;
static const maxon::Float TARGET_REACH = 36.0;
// How far a socket's tab takes a click outside and inside the node, in pixels.
static const maxon::Float TAB_OUTSIDE = 12.0;
static const maxon::Float TAB_INSIDE = 6.0;
// The title strip's least height and the buttons above it, in pixels.
static const maxon::Float STRIP_LEAST = 16.0;
static const cinema::Int32 BUTTON_WIDTH = 30;
static const cinema::Int32 BUTTON_HEIGHT = 28;
static const cinema::Int32 BUTTON_GAP = 4;

GraphCanvas::~GraphCanvas()
{
	DeleteObj(_source);
	cinema::BaseBitmap::Free(_preview);
}

// ---- The graph -------------------------------------------------------------------------------------------------------

void GraphCanvas::SetSource(GraphSource* source, const maxon::String& message)
{
	DeleteObj(_source);
	_source = source;
	_message = message;
	_graph = PanelGraph();
	_layouts.Reset();
	_selected.Reset();
	_selectedRows.Reset();
	_hover = Hit();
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
		_selected.Reset();
		_selectedRows.Reset();
	}
	_hover = Hit();
	Redraw();
}

static maxon::String SectionKey(const PanelNode& node, const PanelSection& section)
{
	return node.key + "/"_s + section.id;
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

	PanelGraph graph;
	_source->Load(graph) iferr_return;
	for (PanelNode& node : graph.nodes)
	{
		for (PanelSection& section : node.sections)
		{
			const maxon::String key = SectionKey(node, section);
			for (const maxon::String& toggled : _toggled)
			{
				if (toggled == key)
					section.open = !section.open;
			}
		}
	}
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
		RowRef ref;
		ref.node = _graph.FindNode(entry.first);
		for (maxon::Int row = 0; ref.node != NOTOK && row < _graph.nodes[ref.node].rows.GetCount(); ++row)
		{
			if (_graph.nodes[ref.node].rows[row].id == entry.second)
				ref.row = row;
		}
		if (ref.IsValid())
		{
			_selectedRows.Append(ref) iferr_return;
		}
	}
	return maxon::OK;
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
void GraphCanvas::Edited(const maxon::Result<void>& result, const maxon::Char* what)
{
	if (result == maxon::FAILED)
		ApplicationOutput("Cycles Render: node graph: @ failed. @", maxon::String(what), result.GetError());
	// The gesture has done its work: Refresh() waits only for one that goes on.
	_dragging = false;
	Refresh(true);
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

void GraphCanvas::ToggleSection(maxon::Int node, maxon::Int section)
{
	PanelSection& entry = _graph.nodes[node].sections[section];
	entry.open = !entry.open;
	const maxon::String key = SectionKey(_graph.nodes[node], entry);
	maxon::Bool known = false;
	for (maxon::Int i = _toggled.GetCount() - 1; i >= 0; --i)
	{
		if (_toggled[i] != key)
			continue;
		_toggled.Erase(i) iferr_ignore("An array is only made shorter.");
		known = true;
	}
	if (!known)
		_toggled.Append(key) iferr_ignore("The section would close again when the graph is read again.");
	LayoutAll() iferr_ignore("The layout keeps its size here.");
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

void GraphCanvas::SelectNode(maxon::Int node, cinema::Int32 qualifier)
{
	const maxon::Bool toggle = (qualifier & (cinema::QSHIFT | cinema::QCTRL)) != 0;
	if (!toggle)
		_selectedRows.Reset();
	Choose(_selected, node, toggle);
}

void GraphCanvas::SelectRow(const RowRef& row, cinema::Int32 qualifier)
{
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
	{
		_selected.Reset();
		_selectedRows.Reset();
	}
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
	hit.at.node = index;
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
		else if (!inside)
			return Hit();
		else if (GetControlRect(node, layout, row).Contains(ux, uy) && side != ROWSIDE::OUTPUT && !node.rows[row].wired)
			hit.part = PART::CONTROL;
		else
			hit.part = PART::ROW;
		return hit;
	}
	if (!inside)
		return Hit();
	hit.part = PART::NODE;
	for (maxon::Int section = 0; section < node.sections.GetCount(); ++section)
	{
		if (GetSectionRect(node, layout, section).Contains(ux, uy))
		{
			hit.part = PART::SECTION;
			hit.section = section;
		}
	}
	return hit;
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
		const PanelWire& wire = _graph.wires[i];
		const WireCurve curve(GetSocketPoint(_graph.nodes[wire.from.node], _layouts[wire.from.node], wire.from.row),
			GetSocketPoint(_graph.nodes[wire.to.node], _layouts[wire.to.node], wire.to.row));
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
	// The buttons that show: of the selected nodes and of the one under the mouse.
	for (maxon::Int i = -1; i < _selected.GetCount(); ++i)
	{
		const maxon::Int node = i < 0 ? _hover.at.node : _selected[i];
		if (node == NOTOK)
			continue;
		for (maxon::Int button = 0; button < 2; ++button)
		{
			if (!GetButtonRect(node, button).Contains(cinema::Int32(x), cinema::Int32(y)))
				continue;
			hit.part = button ? PART::SIZE : PART::SOLO;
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

// Where the pulled wire goes with the mouse at (@p x, @p y): the row under it, else the nearest one near enough. Only rows
// that take the wire count, so nothing lights up that would refuse it.
RowRef GraphCanvas::FindTarget(maxon::Float x, maxon::Float y) const
{
	const RowRef& from = _pull.from[0];
	const Hit hit = FindHit(x, y);
	if (hit.at.IsValid())
		return _graph.CanConnect(from, hit.at) ? hit.at : RowRef();
	RowRef target;
	const maxon::Float ux = FromX(x);
	const maxon::Float uy = FromY(y);
	const maxon::Float reach = TARGET_REACH / _zoom;
	maxon::Float nearest = reach;
	for (maxon::Int node = 0; node < _graph.nodes.GetCount(); ++node)
	{
		const UnitRect box = GetNodeRect(_graph.nodes[node], _layouts[node]);
		if (node == from.node || !UnitRect{ box.x1 - reach, box.y1 - reach, box.x2 + reach, box.y2 + reach }.Contains(ux, uy))
			continue;
		for (maxon::Int row = 0; row < _graph.nodes[node].rows.GetCount(); ++row)
		{
			if (!_layouts[node].shown[row])
				continue;
			const UnitRect rect = GetRowRect(_graph.nodes[node], _layouts[node], row);
			const maxon::Float dx = maxon::Max(maxon::Max(rect.x1 - ux, ux - rect.x2), 0.0);
			const maxon::Float dy = maxon::Max(maxon::Max(rect.y1 - uy, uy - rect.y2), 0.0);
			const maxon::Float distance = maxon::Vector2d(dx, dy).GetLength();
			const RowRef ref = { node, row };
			if (distance < nearest && _graph.CanConnect(from, ref))
			{
				nearest = distance;
				target = ref;
			}
		}
	}
	return target;
}

void GraphCanvas::SetHover(const Hit& hit)
{
	if (hit == _hover && hit.wire == _hover.wire)
		return;
	_hover = hit;
	Redraw();
}

// ---- The gestures ----------------------------------------------------------------------------------------------------

template <typename STEP> DRAGEND GraphCanvas::Follow(const CanvasPress& press, STEP&& step)
{
	if (!_script)
		return DragWithKeys(press.channel, press.x, press.y, press.qualifier, step);
	for (const DragStep& at : *_script)
		step(at);
	return _scriptEscapes ? DRAGEND::CANCELLED : DRAGEND::DROPPED;
}

// Whether a press has become a drag: once the mouse has gone far enough it stays one.
static maxon::Bool IsFar(const CanvasPress& press, const DragStep& at, maxon::Bool& started)
{
	const maxon::Vector2d way(maxon::Float(at.x - press.x), maxon::Float(at.y - press.y));
	started = started || way.GetLength() >= DRAG_THRESHOLD;
	return started;
}

GraphCanvas::OUTCOME GraphCanvas::PanView(const CanvasPress& press)
{
	const maxon::Float panX = _panX;
	const maxon::Float panY = _panY;
	maxon::Bool started = false;
	const DRAGEND end = Follow(press, [&](const DragStep& at)
		{
			IsFar(press, at, started);
			// From the first pixel on: the view sticks to the mouse.
			_panX = panX + maxon::Float(at.x - press.x);
			_panY = panY + maxon::Float(at.y - press.y);
			Redraw();
		});
	if (end == DRAGEND::GONE)
		return OUTCOME::GONE;
	return started ? OUTCOME::DRAGGED : OUTCOME::CLICK;
}

void GraphCanvas::ZoomView(const CanvasPress& press)
{
	cinema::Int32 last = press.x;
	Follow(press, [&](const DragStep& at)
		{
			ZoomAbout(maxon::Pow(1.005, maxon::Float(at.x - last)), press.x, press.y);
			last = at.x;
			Redraw();
		});
}

void GraphCanvas::DragMinimap(const CanvasPress& press)
{
	const WidgetRect map = GetMinimapRect();
	const UnitRect units = GetMinimapUnits();
	auto show = [&](cinema::Int32 x, cinema::Int32 y)
	{
		SetView(_zoom, units.x1 + (units.x2 - units.x1) * maxon::Float(x - map.x1) / maxon::Float(map.GetWidth()),
			units.y1 + (units.y2 - units.y1) * maxon::Float(y - map.y1) / maxon::Float(map.GetHeight()));
		Redraw();
	};
	show(press.x, press.y);
	Follow(press, [&](const DragStep& at) { show(at.x, at.y); });
}

// Moves the node pressed, with the others when it is one of several selected.
GraphCanvas::OUTCOME GraphCanvas::DragNodes(const CanvasPress& press, maxon::Int node)
{
	maxon::Bool started = false;
	const DRAGEND end = Follow(press, [&](const DragStep& at)
		{
			if (!IsFar(press, at, started))
				return;
			if (!_moving)
			{
				if (!IsSelected(node))
					SelectNode(node, press.qualifier & cinema::QSHIFT);
				_moving = true;
			}
			_moveX = maxon::Float(at.x - press.x) / _zoom;
			_moveY = maxon::Float(at.y - press.y) / _zoom;
			Redraw();
		});
	if (end == DRAGEND::GONE)
		return OUTCOME::GONE;
	_moving = false;
	if (!started)
		return OUTCOME::CLICK;
	if (end == DRAGEND::DROPPED)
	{
		for (const maxon::Int moved : _selected)
		{
			_graph.nodes[moved].x = maxon::Floor(_graph.nodes[moved].x + _moveX + 0.5);
			_graph.nodes[moved].y = maxon::Floor(_graph.nodes[moved].y + _moveY + 0.5);
		}
		Edited(_source->MoveNodes(_graph, _selected), "moving the nodes");
	}
	_moveX = 0.0;
	_moveY = 0.0;
	Redraw();
	return OUTCOME::DRAGGED;
}

void GraphCanvas::DragBand(const CanvasPress& press)
{
	maxon::Bool started = false;
	cinema::Int32 qualifier = press.qualifier;
	const DRAGEND end = Follow(press, [&](const DragStep& at)
		{
			qualifier = at.qualifier;
			if (!IsFar(press, at, started))
				return;
			_banding = true;
			_band = { FromX(maxon::Min(press.x, at.x)), FromY(maxon::Min(press.y, at.y)), FromX(maxon::Max(press.x, at.x)), FromY(maxon::Max(press.y, at.y)) };
			Redraw();
		});
	if (end == DRAGEND::GONE)
		return;
	_banding = false;
	if (end == DRAGEND::DROPPED)
	{
		if (started)
		{
			SelectBand(_band, qualifier);
		}
		else if (!(press.qualifier & (cinema::QSHIFT | cinema::QCTRL)))
		{
			_selected.Reset();
			_selectedRows.Reset();
		}
	}
	Redraw();
}

GraphCanvas::OUTCOME GraphCanvas::DragSlider(const CanvasPress& press, const RowRef& ref)
{
	const PanelRow before = _graph.GetRow(ref);
	maxon::Bool started = false;
	cinema::Int32 last = press.x;
	maxon::Float value = before.number;
	// Over its whole width a slider has its whole range; a number without one goes by its step a pixel.
	const maxon::Float speed = before.slider ? (before.high - before.low) / (NODE_WIDTH * _zoom) : before.step > 0.0 ? before.step * 0.5 : 0.01;
	const DRAGEND end = Follow(press, [&](const DragStep& at)
		{
			if (!IsFar(press, at, started))
				return;
			value += maxon::Float(at.x - last) * speed * (at.qualifier & cinema::QSHIFT ? 0.1 : 1.0);
			last = at.x;
			if (before.slider)
				value = maxon::ClampValue(value, maxon::Min(before.low, before.number), maxon::Max(before.high, before.number));
			_graph.nodes[ref.node].rows[ref.row].number = before.whole ? maxon::Floor(value + 0.5) : maxon::Floor(value * 1000.0 + 0.5) / 1000.0;
			Redraw();
		});
	if (end == DRAGEND::GONE)
		return OUTCOME::GONE;
	if (!started)
		return OUTCOME::CLICK;
	if (end == DRAGEND::DROPPED)
		StoreValue(ref, before);
	else
		_graph.nodes[ref.node].rows[ref.row] = before;
	Redraw();
	return OUTCOME::DRAGGED;
}

// Stores the value a row has now, as one step; nothing when it is what it was.
void GraphCanvas::StoreValue(const RowRef& ref, const PanelRow& before)
{
	const PanelRow& row = _graph.GetRow(ref);
	if (row.number == before.number && row.text == before.text && row.vector == before.vector)
		return;
	Edited(_source->SetValue(_graph, ref), "setting the value");
}

// Pulls a wire from a row: from all selected ones on its side when it is one of several, and with @p takeOff the end of the wire that
// is in it.
GraphCanvas::OUTCOME GraphCanvas::DragWire(const CanvasPress& press, const RowRef& row, maxon::Bool takeOff)
{
	maxon::Bool started = false;
	const maxon::Bool several = IsRowSelected(row) && _selectedRows.GetCount() > 1;
	const DRAGEND end = Follow(press, [&](const DragStep& at)
		{
			if (!IsFar(press, at, started))
				return;
			if (!_pull.active)
			{
				_pull = Pull();
				_pull.active = true;
				_pull.taken = takeOff && !several ? _graph.FindWireTo(row) : NOTOK;
				if (_pull.taken != NOTOK)
					_pull.from.Append(_graph.wires[_pull.taken].from) iferr_ignore("Out of memory: the pull ends below.");
				for (maxon::Int i = 0; several && i < _selectedRows.GetCount(); ++i)
				{
					if (_graph.GetRow(_selectedRows[i]).side == _graph.GetRow(row).side)
						_pull.from.Append(_selectedRows[i]) iferr_ignore("Out of memory: this one is not wired.");
				}
				if (_pull.from.IsEmpty())
					_pull.from.Append(row) iferr_ignore("Out of memory: the pull ends below.");
				_pull.active = _pull.from.IsPopulated();
				if (!_pull.active)
					return;
			}
			_pull.end = maxon::Vector2d(FromX(at.x), FromY(at.y));
			_pull.target = FindTarget(at.x, at.y);
			Redraw();
		});
	if (end == DRAGEND::GONE)
		return OUTCOME::GONE;
	if (!started)
		return OUTCOME::CLICK;
	if (end == DRAGEND::DROPPED && _pull.active)
	{
		AreaGuard guard(*this);
		DropWire();
		if (!guard.IsAlive())
			return OUTCOME::GONE;
	}
	_pull = Pull();
	Redraw();
	return OUTCOME::DRAGGED;
}

// The wires a drop on the target changes. Several values go in the order of their selection: the first to the row under the
// mouse, each next one to the next row below that takes it and has no wire.
maxon::Result<void> GraphCanvas::PlanDrop(maxon::BaseArray<PanelWire>& remove, maxon::BaseArray<PanelWire>& add) const
{
	iferr_scope;
	const RowRef target = _pull.target;
	if (_pull.taken != NOTOK)
	{
		if (_graph.wires[_pull.taken].to == target)
			return maxon::OK;
		remove.Append(_graph.wires[_pull.taken]) iferr_return;
	}
	if (_graph.GetRow(target).side == ROWSIDE::OUTPUT)
	{
		for (const RowRef& input : _pull.from)
		{
			if (_graph.CanConnect(target, input))
			{
				add.Append(PanelWire{ target, input }) iferr_return;
			}
		}
		return maxon::OK;
	}
	RowRef next = target;
	for (const RowRef& from : _pull.from)
	{
		const maxon::Int count = _graph.nodes[target.node].rows.GetCount();
		while (next.row < count && !(_graph.CanConnect(from, next) && _layouts[next.node].shown[next.row] && (next == target || !_graph.GetRow(next).wired)))
			++next.row;
		if (next.row >= count)
			break;
		add.Append(PanelWire{ from, next }) iferr_return;
		++next.row;
	}
	return maxon::OK;
}

void GraphCanvas::DropWire()
{
	maxon::BaseArray<PanelWire> remove;
	maxon::BaseArray<PanelWire> add;
	if (_pull.target.IsValid())
	{
		iferr (PlanDrop(remove, add))
			return;
		if (add.IsEmpty())
			return;
		Edited(_source->ChangeWires(_graph, remove, add), "connecting");
		return;
	}
	// On the empty board: a new node with a socket for the wire. Nothing chosen: a wire taken off stays where it was.
	const Hit hit = FindHit(ToX(_pull.end.x), ToY(_pull.end.y));
	if (hit.part != PART::BOARD && hit.part != PART::WIRE)
		return;
	if (_pull.taken != NOTOK)
	{
		iferr (remove.Append(_graph.wires[_pull.taken]))
			return;
	}
	AddFromMenu(_pull.end.x, _pull.end.y, _pull.from[0], remove);
}

void GraphCanvas::RemoveWire(maxon::Int wire)
{
	maxon::BaseArray<PanelWire> remove;
	iferr (remove.Append(_graph.wires[wire]))
		return;
	Edited(_source->ChangeWires(_graph, remove, maxon::BaseArray<PanelWire>()), "removing the wire");
}

// ---- A press ---------------------------------------------------------------------------------------------------------

void GraphCanvas::HandlePress(const CanvasPress& press)
{
	if (!_source)
		return;
	AreaGuard guard(*this);
	_dragging = true;
	const maxon::Bool alt = (press.qualifier & cinema::QALT) != 0;
	const Hit hit = FindHit(press.x, press.y);
	// Alt before the press moves the view, whatever is under the mouse.
	if (press.channel == cinema::BFM_INPUT_MOUSEMIDDLE || (alt && press.channel == cinema::BFM_INPUT_MOUSELEFT))
		PanView(press);
	else if (alt)
		ZoomView(press);
	else if (press.channel == cinema::BFM_INPUT_MOUSELEFT)
		HandleLeft(press, hit);
	else
		HandleRight(press, hit);
	if (!guard.IsAlive())
		return;
	_dragging = false;
	Redraw();
}

void GraphCanvas::HandleRight(const CanvasPress& press, const Hit& hit)
{
	const maxon::Bool pulls = hit.at.IsValid() && _graph.GetRow(hit.at).socket != SOCKET::NONE;
	// From anywhere on a row a wire, everywhere else the view.
	if ((pulls ? DragWire(press, hit.at, false) : PanView(press)) == OUTCOME::CLICK)
		ShowContextMenu(hit);
}

void GraphCanvas::HandleLeft(const CanvasPress& press, const Hit& hit)
{
	const maxon::Bool several = (press.qualifier & (cinema::QSHIFT | cinema::QCTRL)) != 0;
	switch (hit.part)
	{
		case PART::MINIMAP:
			DragMinimap(press);
			return;
		case PART::SOLO:
		case PART::SIZE:
			cinema::StatusSetText(hit.part == PART::SOLO ? "Cycles Render: showing a single node is not built yet."_s : "Cycles Render: the sizes of a node are not built yet."_s);
			return;
		case PART::WIRE:
			if (press.twice)
				RemoveWire(hit.wire);
			else
				DragBand(press);
			return;
		case PART::BOARD:
			DragBand(press);
			return;
		case PART::SECTION:
			if (DragNodes(press, hit.at.node) == OUTCOME::CLICK)
				ToggleSection(hit.at.node, hit.section);
			return;
		case PART::NODE:
		{
			const maxon::Bool was = IsSelected(hit.at.node);
			if (!was && !several)
			{
				SelectNode(hit.at.node, 0);
				Redraw();
			}
			// Released without a drag: with a key it is added or taken out, without one it alone stays.
			if (DragNodes(press, hit.at.node) == OUTCOME::CLICK && (was || several))
				SelectNode(hit.at.node, press.qualifier);
			return;
		}
		default:
			break;
	}

	const PanelRow& row = _graph.GetRow(hit.at);
	if (hit.part == PART::CONTROL && !several)
	{
		if (row.control == CONTROL::SWITCH)
		{
			const PanelRow before = row;
			_graph.nodes[hit.at.node].rows[hit.at.row].number = before.number != 0.0 ? 0.0 : 1.0;
			StoreValue(hit.at, before);
		}
		else if (row.control == CONTROL::OPTION)
		{
			ChooseOption(hit.at);
		}
		else
		{
			ChooseColor(hit.at);
		}
		return;
	}
	OUTCOME outcome = OUTCOME::CLICK;
	const maxon::Bool slides = row.control == CONTROL::NUMBER && row.side != ROWSIDE::OUTPUT && !(row.side == ROWSIDE::INPUT && row.wired);
	if (hit.part == PART::TAB)
		outcome = DragWire(press, hit.at, row.side == ROWSIDE::INPUT);
	else if (slides && !(IsRowSelected(hit.at) && _selectedRows.GetCount() > 1))
		outcome = DragSlider(press, hit.at);
	else if (row.socket == SOCKET::NONE)
		outcome = DragNodes(press, hit.at.node);
	else
		outcome = DragWire(press, hit.at, false);
	if (outcome == OUTCOME::CLICK)
		SelectRow(hit.at, press.qualifier);
}

void GraphCanvas::Play(const CanvasPress& press, const maxon::BaseArray<DragStep>& steps, maxon::Bool escape)
{
	_script = &steps;
	_scriptEscapes = escape;
	HandlePress(press);
	_script = nullptr;
}

void GraphCanvas::GetPlace(PLACE place, const RowRef& row, cinema::Int32& x, cinema::Int32& y) const
{
	const PanelNode& node = _graph.nodes[row.node];
	const NodeLayout& layout = _layouts[row.node];
	UnitRect rect = { node.x, node.y - NODE_TITLE, node.x + NODE_WIDTH, node.y };
	if (place == PLACE::CONTROL)
		rect = GetControlRect(node, layout, row.row);
	else if (place != PLACE::TITLE)
		rect = GetRowRect(node, layout, row.row);
	if (place == PLACE::TAB)
		rect.x1 = rect.x2 = GetSocketPoint(node, layout, row.row).x;
	x = cinema::Int32(ToX((rect.x1 + rect.x2) * 0.5));
	y = cinema::Int32(ToY((rect.y1 + rect.y2) * 0.5));
}

// ---- Menus -----------------------------------------------------------------------------------------------------------

void GraphCanvas::ChooseOption(const RowRef& ref)
{
	if (_script)
		return;
	const PanelRow before = _graph.GetRow(ref);
	maxon::BaseArray<maxon::Tuple<maxon::String, maxon::String>> options;
	iferr (SplitOptions(before.options, options))
		return;
	cinema::BaseContainer menu;
	for (maxon::Int i = 0; i < options.GetCount(); ++i)
		menu.InsData(FIRST_POPUP_ID + cinema::Int32(i), options[i].second + (options[i].first == before.text ? "&c&"_s : maxon::String()));
	AreaGuard guard(*this);
	const maxon::Int chosen = ShowMenu(menu, true) - FIRST_POPUP_ID;
	if (!guard.IsAlive() || chosen < 0 || chosen >= options.GetCount())
		return;
	_graph.nodes[ref.node].rows[ref.row].text = options[chosen].first;
	StoreValue(ref, before);
}

void GraphCanvas::ChooseColor(const RowRef& ref)
{
	if (_script)
		return;
	const PanelRow before = _graph.GetRow(ref);
	cinema::Vector color = before.vector;
	AreaGuard guard(*this);
	const maxon::Bool chosen = cinema::GeChooseColor(&color, 0);
	if (!guard.IsAlive() || !chosen)
		return;
	_graph.nodes[ref.node].rows[ref.row].vector = color;
	StoreValue(ref, before);
}

void GraphCanvas::ShowContextMenu(const Hit& hit)
{
	if (_script)
		return;
	if (hit.at.node != NOTOK && !IsSelected(hit.at.node))
	{
		SelectNode(hit.at.node, 0);
		Redraw();
	}
	enum { ADD = FIRST_POPUP_ID, FRAME, REMOVE_WIRE };
	cinema::BaseContainer menu;
	menu.InsData(ADD, "Add Node..."_s);
	if (hit.part == PART::WIRE)
		menu.InsData(REMOVE_WIRE, "Remove Wire"_s);
	menu.InsData(0, maxon::String());
	menu.InsData(FRAME, _selected.GetCount() > 1 ? "Frame Selected Nodes"_s : "Frame All"_s);
	cinema::BaseContainer state;
	cinema::Int32 x = GetWidth() / 2;
	cinema::Int32 y = GetHeight() / 2;
	if (GetInputState(cinema::BFM_INPUT_MOUSE, cinema::BFM_INPUT_MOUSERIGHT, state))
		GetMouse(state, x, y);
	AreaGuard guard(*this);
	const cinema::Int32 chosen = ShowMenu(menu);
	if (!guard.IsAlive())
		return;
	if (chosen == ADD)
		AddFromMenu(FromX(x), FromY(y), RowRef(), maxon::BaseArray<PanelWire>());
	else if (chosen == FRAME)
		Frame();
	else if (chosen == REMOVE_WIRE)
		RemoveWire(hit.wire);
}

void GraphCanvas::OpenAddMenu()
{
	if (_source)
		AddFromMenu(FromX(GetWidth() * 0.5), FromY(GetHeight() * 0.5), RowRef(), maxon::BaseArray<PanelWire>());
}

// Opens the menu of nodes, those with a socket for the wire from @p wireFrom when there is one, and adds the chosen one.
void GraphCanvas::AddFromMenu(maxon::Float x, maxon::Float y, const RowRef& wireFrom, const maxon::BaseArray<PanelWire>& remove)
{
	if (_script)
		return;
	const SOCKET* match = nullptr;
	SOCKET socket = SOCKET::NONE;
	ROWSIDE side = ROWSIDE::INPUT;
	if (wireFrom.IsValid())
	{
		socket = _graph.GetRow(wireFrom).socket;
		match = &socket;
		side = _graph.GetRow(wireFrom).side == ROWSIDE::OUTPUT ? ROWSIDE::INPUT : ROWSIDE::OUTPUT;
	}
	maxon::BaseArray<AddableNode> nodes;
	iferr (_source->GetAddable(match, side, nodes))
		return;
	static const maxon::Char* const TITLES[maxon::Int(NODETAG::COUNT)] = { "Shader", "Texture", "Input", "Output", "Color", "Vector", "Converter", "Group" };
	cinema::BaseContainer menu;
	for (maxon::Int tag = 0; tag < maxon::Int(NODETAG::COUNT); ++tag)
	{
		cinema::BaseContainer submenu;
		submenu.InsData(1, maxon::String(TITLES[tag]));   // the submenu's own title
		maxon::Bool any = false;
		for (maxon::Int i = 0; i < nodes.GetCount(); ++i)
		{
			if (maxon::Int(nodes[i].tag) != tag)
				continue;
			submenu.InsData(FIRST_POPUP_ID + cinema::Int32(i), nodes[i].label);
			any = true;
		}
		if (any)
			menu.InsData(cinema::Int32(tag) + 1, submenu);
	}
	AreaGuard guard(*this);
	const maxon::Int chosen = ShowMenu(menu, true) - FIRST_POPUP_ID;
	if (!guard.IsAlive() || chosen < 0 || chosen >= nodes.GetCount())
		return;
	// Beside the wire's end, so that the wire's socket comes near it.
	const maxon::Float left = wireFrom.IsValid() && side == ROWSIDE::OUTPUT ? x - NODE_WIDTH : x;
	Edited(_source->AddNode(_graph, nodes[chosen].id, maxon::Floor(left), maxon::Floor(y), wireFrom, remove), "adding the node");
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
	if (msg.GetInt32(cinema::BFM_INPUT_DEVICE) != cinema::BFM_INPUT_MOUSE)
		return false;
	CanvasPress press;
	press.channel = msg.GetInt32(cinema::BFM_INPUT_CHANNEL);
	press.qualifier = msg.GetInt32(cinema::BFM_INPUT_QUALIFIER);
	press.twice = msg.GetBool(cinema::BFM_INPUT_DOUBLECLICK);
	GetMouse(msg, press.x, press.y);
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
		const Hit hit = FindHit(x, y);
		SetHover(hit);
		result.SetId(cinema::BFM_GETCURSORINFO);
		result.SetInt32(cinema::RESULT_CURSOR, cinema::MOUSE_NORMAL);
		if (hit.part == PART::SOLO)
			result.SetString(cinema::RESULT_BUBBLEHELP, "Solo: show this node alone (not built yet)"_s);
		else if (hit.part == PART::SIZE)
			result.SetString(cinema::RESULT_BUBBLEHELP, "The node's size: all options, the wired ones, or small (not built yet)"_s);
		return true;
	}
	if (msg.GetId() == cinema::BFM_CURSORINFO_REMOVE)
		SetHover(Hit());
	return WidgetArea::Message(msg, result);
}

} // namespace cyclesrender
