// SPDX-License-Identifier: Apache-2.0
// What the mouse does on the canvas of the node graph panel with a button down (graph_canvas.h). Reading order: the view, moving nodes
// (with Ctrl a copy, with Alt out of and into a line), the rubber band, a value, a wire (with Shift through several nodes), and
// the press that starts one of them (HandlePress).

#include "c4d.h"
#include "c4d_gui.h"

#include "graph_canvas.h"

namespace cyclesrender
{

// A press becomes a drag when the mouse has gone this far, in pixels.
static const maxon::Float DRAG_THRESHOLD = 4.0;
// How near a row a pulled wire has to be, in pixels.
static const maxon::Float TARGET_REACH = 36.0;

template <typename STEP> DRAGEND GraphCanvas::Follow(const CanvasPress& press, STEP&& step)
{
	if (!_script)
		return DragWithKeys(press.channel, press.x, press.y, press.qualifier, step);
	for (const DragStep& at : *_script)
	{
		step(at);
		for (cinema::Int32 waited = 0; waited < _pace; waited += 5)
		{
			DragRests();
			cinema::GeSleep(5);
		}
	}
	if (_pause && _script->IsPopulated())
	{
		_pause();
		_pause = nullptr;
	}
	return _scriptEscapes ? DRAGEND::CANCELLED : DRAGEND::DROPPED;
}

// Whether a press has become a drag: once the mouse has gone far enough it stays one.
static maxon::Bool IsFar(const CanvasPress& press, const DragStep& at, maxon::Bool& started)
{
	const maxon::Vector2d way(maxon::Float(at.x - press.x), maxon::Float(at.y - press.y));
	started = started || way.GetLength() >= DRAG_THRESHOLD;
	return started;
}

// ---- The view --------------------------------------------------------------------------------------------------------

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

// ---- Nodes -----------------------------------------------------------------------------------------------------------

void GraphCanvas::StartMove(maxon::Int node, cinema::Int32 qualifier)
{
	if (!IsSelected(node))
		SelectNode(node, qualifier & cinema::QSHIFT);
	_move = Move();
	// (The folder's own inputs and outputs can be moved too, if nothing else.)
	iferr (_move.nodes.CopyFrom(_selected))
		return;
	_move.active = _move.nodes.IsPopulated();
}

// With Alt: the wires as if the dragged nodes were out of their line already, and the wire the node under the mouse lies on. The one
// whose curve is nearest to the node's middle wins; one the nodes cannot go into does not light up.
maxon::Result<void> GraphCanvas::FindLine(maxon::Int node)
{
	iferr_scope;
	if (!_move.pulling)
	{
		_move.pulling = true;
		_move.out.Reset();
		PlanTakeOut(_graph, _move.nodes, _move.out) iferr_return;
		GetWiresAfter(_graph, _move.out, _move.wires) iferr_return;
	}
	_move.target = NOTOK;
	UnitRect box = GetNodeRect(_graph.nodes[node], _layouts[node]);
	box = { box.x1 + _move.x, box.y1 + _move.y, box.x2 + _move.x, box.y2 + _move.y };
	maxon::Float nearest = maxon::LIMIT<maxon::Float>::MAX;
	for (maxon::Int i = 0; i < _move.wires.GetCount(); ++i)
	{
		const WireCurve curve = GetCurve(_move.wires[i]);
		if (!curve.Crosses(box))
			continue;
		const maxon::Float distance = curve.GetDistance((box.x1 + box.x2) * 0.5, (box.y1 + box.y2) * 0.5);
		if (distance >= nearest)
			continue;
		WirePlan plan;
		const maxon::Bool possible = PlanInsert(_graph, _move.nodes, _move.wires[i], plan) iferr_return;
		if (!possible)
			continue;
		nearest = distance;
		_move.target = i;
	}
	return maxon::OK;
}

// Moves the node pressed, with the others when it is one of several selected. The keys count as they are at each step of the
// mouse, Ctrl from then on: it is easily let go just before the button.
GraphCanvas::OUTCOME GraphCanvas::DragNodes(const CanvasPress& press, maxon::Int node)
{
	maxon::Bool started = false;
	const DRAGEND end = Follow(press, [&](const DragStep& at)
		{
			if (!IsFar(press, at, started))
				return;
			if (!_move.active)
			{
				StartMove(node, press.qualifier);
				if (!_move.active)
					return;
			}
			_move.x = maxon::Float(at.x - press.x) / _zoom;
			_move.y = maxon::Float(at.y - press.y) / _zoom;
			_move.copying = _move.copying || (at.qualifier & cinema::QCTRL) != 0;
			maxon::Bool borders = false;
			for (const maxon::Int moved : _move.nodes)
				borders = borders || _graph.nodes[moved].border;
			if ((at.qualifier & cinema::QALT) && !_move.copying && !borders)
			{
				iferr (FindLine(node))
					_move.pulling = false;
			}
			else
			{
				_move.pulling = false;
			}
			Redraw();
		});
	if (end == DRAGEND::GONE)
		return OUTCOME::GONE;
	if (!started)
		return OUTCOME::CLICK;
	if (end == DRAGEND::DROPPED && _move.active)
		DropNodes();
	_move = Move();
	Redraw();
	return OUTCOME::DRAGGED;
}

void GraphCanvas::DropNodes()
{
	if (_move.copying)
	{
		NodeKeys made;
		const maxon::Result<void> result = _source->Duplicate(_graph, _move.nodes, maxon::Floor(_move.x + 0.5), maxon::Floor(_move.y + 0.5), made);
		Edited(result, "duplicating the nodes", &made);
		return;
	}
	GraphEdit edit;
	iferr (edit.move.CopyFrom(_move.nodes))
		return;
	for (const maxon::Int moved : _move.nodes)
	{
		_graph.nodes[moved].x = maxon::Floor(_graph.nodes[moved].x + _move.x + 0.5);
		_graph.nodes[moved].y = maxon::Floor(_graph.nodes[moved].y + _move.y + 0.5);
	}
	if (_move.pulling)
	{
		WirePlan plan;
		if (_move.target == NOTOK)
		{
			plan = std::move(_move.out);
		}
		else
		{
			iferr (PlanInsert(_graph, _move.nodes, _move.wires[_move.target], plan))
				return;
		}
		edit.remove = std::move(plan.remove);
		edit.add = std::move(plan.add);
	}
	Edited(_source->Apply(_graph, edit), "moving the nodes");
}

maxon::Result<void> GraphCanvas::GetResized(maxon::Int node, maxon::BaseArray<maxon::Int>& nodes) const
{
	iferr_scope;
	if (IsSelected(node))
	{
		nodes.CopyFrom(_selected) iferr_return;
	}
	else
	{
		nodes.Append(node) iferr_return;
	}
	return maxon::OK;
}

GraphCanvas::OUTCOME GraphCanvas::DragWidth(const CanvasPress& press, maxon::Int node, maxon::Int edge)
{
	struct Before
	{
		maxon::Float x = 0.0;
		maxon::Float width = 0.0;
	};
	maxon::BaseArray<maxon::Int> nodes;
	maxon::BaseArray<Before> before;
	iferr (GetResized(node, nodes))
		return OUTCOME::CLICK;
	for (const maxon::Int index : nodes)
	{
		iferr (before.Append(Before{ _graph.nodes[index].x, _graph.nodes[index].width }))
			return OUTCOME::CLICK;
	}
	auto show = [&](maxon::Float wider)
	{
		for (maxon::Int i = 0; i < nodes.GetCount(); ++i)
		{
			PanelNode& entry = _graph.nodes[nodes[i]];
			entry.width = wider == 0.0 ? before[i].width : maxon::ClampValue(maxon::Floor(before[i].width + wider + 0.5), NODE_NARROWEST, NODE_WIDEST);
			// The other edge stays where it is.
			entry.x = edge < 0 ? before[i].x + before[i].width - entry.width : before[i].x;
		}
		Redraw();
	};
	maxon::Bool started = false;
	const DRAGEND end = Follow(press, [&](const DragStep& at)
		{
			if (IsFar(press, at, started))
				show(maxon::Float(at.x - press.x) * maxon::Float(edge) / _zoom);
		});
	if (end == DRAGEND::GONE)
		return OUTCOME::GONE;
	if (!started)
		return OUTCOME::CLICK;
	maxon::Bool changed = false;
	for (maxon::Int i = 0; i < nodes.GetCount(); ++i)
		changed = changed || _graph.nodes[nodes[i]].width != before[i].width;
	if (end == DRAGEND::CANCELLED)
		show(0.0);
	else if (changed)
		Edited(_source->StoreWidth(_graph, nodes), "changing the node's width");
	return OUTCOME::DRAGGED;
}

void GraphCanvas::ResetWidth(maxon::Int node, maxon::Int edge)
{
	maxon::BaseArray<maxon::Int> nodes;
	iferr (GetResized(node, nodes))
		return;
	maxon::Bool changed = false;
	for (const maxon::Int index : nodes)
	{
		PanelNode& entry = _graph.nodes[index];
		changed = changed || entry.width != NODE_WIDTH;
		entry.x += edge < 0 ? entry.width - NODE_WIDTH : 0.0;
		entry.width = NODE_WIDTH;
	}
	if (changed)
		Edited(_source->StoreWidth(_graph, nodes), "changing the node's width");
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
			SelectBand(_band, qualifier);
		else if (!(press.qualifier & (cinema::QSHIFT | cinema::QCTRL)))
			ClearSelection();
	}
	Redraw();
}

void GraphCanvas::ToggleSection(maxon::Int node, maxon::Int section)
{
	PanelSection& entry = _graph.nodes[node].sections[section];
	entry.open = !entry.open;
	maxon::BaseArray<maxon::Int> nodes;
	iferr (nodes.Append(node))
		return;
	Edited(_source->StoreDisplay(_graph, nodes), "opening the section");
}

// ---- A value ---------------------------------------------------------------------------------------------------------

// A dragged value is stored so often at most, in milliseconds, and never more than a third of the time: what is drawn follows the mouse, and
// the material, with all that Cinema 4D does about a changed graph, a little after it. While the mouse moves it is stored later than when it
// rests: a storing holds up the next move.
static const maxon::Float64 STORE_EVERY = 40.0;
static const maxon::Float64 STORE_MOVING = 80.0;
static const maxon::Float64 STORE_QUIET = 3.0;

void GraphCanvas::DragRests()
{
	if (_rest)
		_rest();
}


GraphCanvas::OUTCOME GraphCanvas::DragSlider(const CanvasPress& press, const RowRef& ref, maxon::Int component)
{
	const PanelRow before = _graph.GetRow(ref);
	maxon::Bool started = false;
	maxon::Bool written = false;
	maxon::Result<void> result = maxon::OK;
	cinema::Int32 last = press.x;
	const maxon::Bool ranged = before.slider && component == NOTOK;
	auto numberOf = [component](PanelRow& row) -> maxon::Float& { return component == NOTOK ? row.number : row.vector[component]; };
	PanelRow first = before;
	const maxon::Float start = numberOf(first);
	maxon::Float value = start;
	// Over its whole width a slider has its whole range; a number without one goes by its step a pixel.
	const maxon::Float speed = ranged ? (before.high - before.low) / (_graph.nodes[ref.node].width * _zoom) : before.step > 0.0 ? before.step * 0.5 : 0.01;
	maxon::Bool waiting = false;	// a value is drawn that is not stored yet
	maxon::Float64 next = 0.0;		// when the next one may be
	auto store = [&]()
	{
		const maxon::TimeValue began = maxon::TimeValue::GetTime();
		result = _source->SetValue(_graph, ref, written ? VALUESTEP::NEXT : VALUESTEP::FIRST);
		written = written || result == maxon::OK;
		waiting = false;
		const maxon::Float64 took = (maxon::TimeValue::GetTime() - began).GetMilliseconds();
		next = cinema::GeGetMilliSeconds() + maxon::Max(STORE_EVERY - took, took * (STORE_QUIET - 1.0));
		++_sliderTimes.stored;
		_sliderTimes.store += took;
	};
	auto storeDue = [&](maxon::Bool moving)
	{
		if (waiting && result == maxon::OK && (_storeEach || !written || cinema::GeGetMilliSeconds() >= next + (moving ? STORE_MOVING : 0.0)))
			store();
	};
	// The last value of a movement is stored when the mouse rests, not first at the end.
	_rest = [&storeDue]() { storeDue(false); };
	AreaGuard guard(*this);
	finally
	{
		if (guard.IsAlive())
			_rest = nullptr;
	};
	const DRAGEND end = Follow(press, [&](const DragStep& at)
		{
			if (!IsFar(press, at, started) || result == maxon::FAILED)
				return;
			const maxon::TimeValue began = maxon::TimeValue::GetTime();
			value += maxon::Float(at.x - last) * speed * (at.qualifier & cinema::QSHIFT ? 0.1 : 1.0);
			last = at.x;
			if (ranged)
				value = maxon::ClampValue(value, maxon::Min(before.low, start), maxon::Max(before.high, start));
			maxon::Float& number = numberOf(_graph.nodes[ref.node].rows[ref.row]);
			const maxon::Float shown = before.whole ? maxon::Floor(value + 0.5) : maxon::Floor(value * 1000.0 + 0.5) / 1000.0;
			if (shown == number)
				return;
			number = shown;
			Redraw();
			waiting = true;
			storeDue(true);
			const maxon::Float64 took = (maxon::TimeValue::GetTime() - began).GetMilliseconds();
			++_sliderTimes.steps;
			_sliderTimes.step += took;
			_sliderTimes.worst = maxon::Max(_sliderTimes.worst, took);
		});
	if (end == DRAGEND::GONE)
		return OUTCOME::GONE;
	if (!started)
		return OUTCOME::CLICK;
	if (end == DRAGEND::DROPPED && waiting && result == maxon::OK)
		store();
	if (end == DRAGEND::CANCELLED && written)
		result = _source->CancelValue();
	else if (end == DRAGEND::CANCELLED)
		_graph.nodes[ref.node].rows[ref.row] = before;
	if (written || result == maxon::FAILED)
		Edited(result, "setting the value");
	Redraw();
	return OUTCOME::DRAGGED;
}

// Stores the value a row has now, as one step; nothing when it is what it was.
void GraphCanvas::StoreValue(const RowRef& ref, const PanelRow& before)
{
	const PanelRow& row = _graph.GetRow(ref);
	if (row.number == before.number && row.text == before.text && row.vector == before.vector)
		return;
	Edited(_source->SetValue(_graph, ref, VALUESTEP::WHOLE), "setting the value");
}

// ---- A wire ----------------------------------------------------------------------------------------------------------

// Pulls from a row: from all selected ones on its side when it is one of several, and with @p takeOff the end of the wire that is
// in it.
void GraphCanvas::StartPull(const RowRef& row, maxon::Bool takeOff)
{
	const maxon::Bool several = IsRowSelected(row) && _selectedRows.GetCount() > 1;
	_pull = Pull();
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
}

RowRef GraphCanvas::FindLinkOut(const Link& link, const RowRef& next) const
{
	if (link.out.IsValid())
		return !next.IsValid() || _graph.CanConnect(link.out, next) ? link.out : RowRef();
	const ROWSIDE side = _graph.GetRow(_pull.from[0]).side;
	const maxon::Int count = _graph.nodes[link.in.node].rows.GetCount();
	// One of the same kind as what comes next, or as what came in, before one that converts.
	const SOCKET kind = _graph.GetRow(next.IsValid() ? next : link.in).socket;
	for (maxon::Int pass = 0; pass < 2; ++pass)
	{
		for (maxon::Int row = 0; row < count; ++row)
		{
			const RowRef out = { link.in.node, row };
			if (_graph.GetRow(out).side == side && (pass || _graph.GetRow(out).socket == kind) && (!next.IsValid() || _graph.CanConnect(out, next)))
				return out;
		}
	}
	return RowRef();
}

RowRef GraphCanvas::FindPullEnd(const RowRef& row) const
{
	const maxon::Bool forward = _graph.GetRow(_pull.from[0]).side == ROWSIDE::OUTPUT;
	// Not back into what the wire comes from, nor into what feeds it.
	auto isBehind = [&](maxon::Int node)
	{
		return node == row.node || (forward ? _graph.Reaches(row.node, node) : _graph.Reaches(node, row.node));
	};
	for (const Link& link : _pull.links)
	{
		if (isBehind(link.in.node))
			return RowRef();
	}
	if (_pull.links.IsPopulated())
	{
		if (isBehind(_pull.from[0].node))
			return RowRef();
		return FindLinkOut(_pull.links[_pull.links.GetCount() - 1], row);
	}
	for (const RowRef& from : _pull.from)
	{
		if (_graph.CanConnect(from, row))
			return from;
	}
	return RowRef();
}

RowRef GraphCanvas::FindPullRow(maxon::Int node) const
{
	RowRef best;
	maxon::Int rank = 6;
	for (maxon::Int row = 0; row < _graph.nodes[node].rows.GetCount(); ++row)
	{
		const RowRef ref = { node, row };
		const PanelRow& entry = _graph.GetRow(ref);
		if (entry.socket == SOCKET::NONE)
			continue;
		const RowRef end = FindPullEnd(ref);
		if (!end.IsValid())
			continue;
		// As FindFittingRow(): one without a wire first, then one of the same kind.
		// A new input or output of the folder before one that is taken.
		const maxon::Int own = entry.fresh ? 3 : (entry.side == ROWSIDE::INPUT && entry.wired ? 4 : 0) + (_graph.GetRow(end).socket == entry.socket ? 0 : 1);
		if (own < rank)
		{
			rank = own;
			best = ref;
		}
	}
	return best;
}

// Where the pulled wire goes with the mouse at (@p x, @p y): the row under it, on the rest of a node the row that fits best, beside the
// nodes the nearest row near enough. Only rows that take the wire count, so nothing lights up that would refuse it.
RowRef GraphCanvas::FindTarget(maxon::Float x, maxon::Float y) const
{
	const Hit hit = FindHit(x, y);
	const maxon::Bool small = hit.at.node != NOTOK && _graph.nodes[hit.at.node].size == NODESIZE::SMALL;
	if (hit.at.IsValid() && !small)
		return FindPullEnd(hit.at).IsValid() ? hit.at : RowRef();
	if (hit.at.node != NOTOK && !IsButton(hit.part))
		return FindPullRow(hit.at.node);
	RowRef target;
	const maxon::Float ux = FromX(x);
	const maxon::Float uy = FromY(y);
	const maxon::Float reach = TARGET_REACH / _zoom;
	maxon::Float nearest = reach;
	for (maxon::Int node = 0; node < _graph.nodes.GetCount(); ++node)
	{
		const UnitRect box = GetNodeRect(_graph.nodes[node], _layouts[node]);
		if (!UnitRect{ box.x1 - reach, box.y1 - reach, box.x2 + reach, box.y2 + reach }.Contains(ux, uy))
			continue;
		auto look = [&](const UnitRect& rect, const RowRef& ref)
		{
			const maxon::Float dx = maxon::Max(maxon::Max(rect.x1 - ux, ux - rect.x2), 0.0);
			const maxon::Float dy = maxon::Max(maxon::Max(rect.y1 - uy, uy - rect.y2), 0.0);
			const maxon::Float distance = maxon::Vector2d(dx, dy).GetLength();
			if (distance >= nearest || !ref.IsValid() || !FindPullEnd(ref).IsValid())
				return;
			nearest = distance;
			target = ref;
		};
		if (_graph.nodes[node].size == NODESIZE::SMALL)
			look(box, FindPullRow(node));
		for (maxon::Int row = 0; row < _graph.nodes[node].rows.GetCount(); ++row)
		{
			if (_layouts[node].shown[row])
				look(GetRowRect(_graph.nodes[node], _layouts[node], row), { node, row });
		}
	}
	return target;
}

// A step of the pull. With Shift the node under the mouse joins the chain: the wire comes in by the row the mouse is on and goes on from
// the row it passed last on the other side. Going back onto the last node without Shift takes it out again.
void GraphCanvas::UpdatePull(const DragStep& at)
{
	const maxon::Bool shift = (at.qualifier & cinema::QSHIFT) != 0;
	_pull.end = maxon::Vector2d(FromX(at.x), FromY(at.y));
	_pull.target = RowRef();
	const Hit hit = FindHit(at.x, at.y);
	const maxon::Int over = hit.at.node;
	if (_pull.links.IsPopulated())
	{
		const maxon::Int index = _pull.links.GetCount() - 1;
		if (over != _pull.links[index].in.node)
		{
			_pull.away = true;
		}
		else if (shift || !_pull.away)
		{
			if (!shift || !hit.at.IsValid() || _graph.GetRow(hit.at).socket == SOCKET::NONE)
				return;
			if (_graph.GetRow(hit.at).side == _graph.GetRow(_pull.links[index].in).side)
			{
				// Asked as if the node were not in the chain yet.
				const Link link = _pull.links[index];
				_pull.links.Resize(index) iferr_ignore("An array is only made shorter.");
				const maxon::Bool fits = FindPullEnd(hit.at).IsValid();
				_pull.links.Append(Link{ fits ? hit.at : link.in, link.out }) iferr_ignore("There was room for it a moment ago.");
			}
			else
			{
				_pull.links[index].out = hit.at;
			}
			return;
		}
		else
		{
			_pull.links.Resize(index) iferr_ignore("An array is only made shorter.");
			_pull.away = true;
		}
	}
	_pull.target = FindTarget(at.x, at.y);
	// An end taken off an input moves, it does not run through nodes; and a node without a way on is where a wire ends.
	if (!shift || _pull.taken != NOTOK || !_pull.target.IsValid() || _pull.target.node != over || !FindLinkOut(Link{ _pull.target, RowRef() }, RowRef()).IsValid())
		return;
	iferr (_pull.links.Append(Link{ _pull.target, RowRef() }))
		return;
	_pull.away = false;
	_pull.target = RowRef();
}

maxon::Bool GraphCanvas::IsPullTarget(const RowRef& row) const
{
	if (_drop.input == row)
		return true;
	if (!_pull.active)
		return false;
	for (const Link& link : _pull.links)
	{
		if (link.in == row || link.out == row)
			return true;
	}
	return _pull.target == row;
}

// The wires a release makes: through the chain's nodes, then into the target. Several values go in the order of their selection
// (PlanDrop).
maxon::Result<void> GraphCanvas::PlanPull(WirePlan& plan) const
{
	iferr_scope;
	if (_pull.taken != NOTOK)
	{
		if (_graph.wires[_pull.taken].to == _pull.target)
			return maxon::OK;
		plan.remove.Append(_graph.wires[_pull.taken]) iferr_return;
	}
	maxon::BaseArray<RowRef> from;
	from.CopyFrom(_pull.from) iferr_return;
	for (maxon::Int i = 0; i <= _pull.links.GetCount(); ++i)
	{
		const maxon::Bool last = i == _pull.links.GetCount();
		const RowRef into = last ? _pull.target : _pull.links[i].in;
		if (!into.IsValid())
			break;
		if (i > 0)
		{
			from.Resize(1) iferr_return;
			from[0] = FindLinkOut(_pull.links[i - 1], into);
			if (!from[0].IsValid())
				break;
		}
		PlanDrop(_graph, from, into, plan) iferr_return;
	}
	RemoveLoops(_graph, plan) iferr_return;
	return maxon::OK;
}

GraphCanvas::OUTCOME GraphCanvas::DragWire(const CanvasPress& press, const RowRef& row, maxon::Bool takeOff)
{
	maxon::Bool started = false;
	const DRAGEND end = Follow(press, [&](const DragStep& at)
		{
			if (!IsFar(press, at, started))
				return;
			if (!_pull.active)
				StartPull(row, takeOff);
			if (!_pull.active)
				return;
			UpdatePull(at);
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

void GraphCanvas::DropWire()
{
	if (_pull.target.IsValid() || _pull.links.IsPopulated())
	{
		WirePlan plan;
		iferr (PlanPull(plan))
			return;
		if (plan.add.IsEmpty())
			return;
		GraphEdit edit;
		edit.remove = std::move(plan.remove);
		edit.add = std::move(plan.add);
		Edited(_source->Apply(_graph, edit), "connecting");
		return;
	}
	// Beside everything that takes it: a new node with a socket for the wire. Nothing chosen: a wire taken off stays where it was.
	const Hit hit = FindHit(ToX(_pull.end.x), ToY(_pull.end.y));
	if (_pull.taken == NOTOK && hit.part != PART::BOARD && hit.part != PART::WIRE)
		return;
	maxon::BaseArray<PanelWire> remove;
	if (_pull.taken != NOTOK)
	{
		iferr (remove.Append(_graph.wires[_pull.taken]))
			return;
	}
	AddFromMenu(_pull.end.x, _pull.end.y, _pull.from[0], remove);
}

void GraphCanvas::RemoveWire(maxon::Int wire)
{
	GraphEdit edit;
	iferr (edit.remove.Append(_graph.wires[wire]))
		return;
	Edited(_source->Apply(_graph, edit), "removing the wire");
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
		ShowContextMenu(hit, press.x, press.y);
}

void GraphCanvas::HandleLeft(const CanvasPress& press, const Hit& hit)
{
	const maxon::Bool several = (press.qualifier & (cinema::QSHIFT | cinema::QCTRL)) != 0;
	switch (hit.part)
	{
		case PART::MINIMAP:
			DragMinimap(press);
			return;
		case PART::HEADER:
			GoToFolder(hit.section);
			return;
		case PART::ENTER:
			EnterFolder(hit.at.node);
			return;
		case PART::SOLO:
			ToggleSolo(hit.at.node);
			return;
		case PART::SIZE:
		{
			// 3, 2, 1, and again.
			const NODESIZE size = _graph.nodes[hit.at.node].size;
			Resize(hit.at.node, size == NODESIZE::SMALL ? NODESIZE::FULL : NODESIZE(maxon::Int(size) - 1));
			return;
		}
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
		case PART::EDGE:
			if (press.twice)
				ResetWidth(hit.at.node, hit.edge);
			else if (DragWidth(press, hit.at.node, hit.edge) == OUTCOME::CLICK)
				SelectNode(hit.at.node, press.qualifier);
			return;
		case PART::NODE:
		{
			if (press.twice && _graph.nodes[hit.at.node].folder)
			{
				EnterFolder(hit.at.node);
				return;
			}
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
			HandleRow(press, hit);
			return;
	}
}

void GraphCanvas::HandleRow(const CanvasPress& press, const Hit& hit)
{
	const maxon::Bool several = (press.qualifier & (cinema::QSHIFT | cinema::QCTRL)) != 0;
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
			OpenOptions(hit.at);
		}
		else if (row.control == CONTROL::BUTTON)
		{
			PressButton(hit.at);
		}
		else
		{
			ChooseColor(hit.at);
		}
		return;
	}
	if (press.twice && !several && hit.part == PART::ROW && CanType(row))
	{
		OpenField(hit.at, FindComponent(hit.at, press.x));
		return;
	}
	OUTCOME outcome = OUTCOME::CLICK;
	const maxon::Bool slides = (row.control == CONTROL::NUMBER && ShowsValue(row)) || hit.component != NOTOK;
	if (hit.part == PART::TAB)
		outcome = DragWire(press, hit.at, row.side == ROWSIDE::INPUT);
	else if (slides && !(IsRowSelected(hit.at) && _selectedRows.GetCount() > 1))
		outcome = DragSlider(press, hit.at, hit.component);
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

} // namespace cyclesrender
