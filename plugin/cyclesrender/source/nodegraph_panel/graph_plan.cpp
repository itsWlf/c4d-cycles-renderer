// SPDX-License-Identifier: Apache-2.0
// Which wires a gesture changes (graph_plan.h).

#include "c4d.h"

#include "graph_plan.h"

namespace cyclesrender
{

static maxon::Bool Holds(const maxon::BaseArray<maxon::Int>& nodes, maxon::Int node)
{
	for (const maxon::Int entry : nodes)
	{
		if (entry == node)
			return true;
	}
	return false;
}

static maxon::Int FindWire(const maxon::BaseArray<PanelWire>& wires, const PanelWire& wire)
{
	for (maxon::Int i = 0; i < wires.GetCount(); ++i)
	{
		if (wires[i] == wire)
			return i;
	}
	return NOTOK;
}

static maxon::Int FindInput(const maxon::BaseArray<PanelWire>& wires, const RowRef& to)
{
	for (maxon::Int i = 0; i < wires.GetCount(); ++i)
	{
		if (wires[i].to == to)
			return i;
	}
	return NOTOK;
}

maxon::Result<void> GetWiresAfter(const PanelGraph& graph, const WirePlan& plan, maxon::BaseArray<PanelWire>& wires)
{
	iferr_scope;
	wires.Reset();
	for (const PanelWire& wire : graph.wires)
	{
		// An input takes one wire: a new one replaces the one there.
		if (FindWire(plan.remove, wire) == NOTOK && FindInput(plan.add, wire.to) == NOTOK)
		{
			wires.Append(wire) iferr_return;
		}
	}
	for (const PanelWire& wire : plan.add)
	{
		wires.Append(wire) iferr_return;
	}
	return maxon::OK;
}

maxon::Int FindFittingRow(const PanelGraph& graph, maxon::Int node, ROWSIDE side, SOCKET socket)
{
	const maxon::BaseArray<PanelRow>& rows = graph.nodes[node].rows;
	for (maxon::Int pass = 0; pass < 4; ++pass)
	{
		for (maxon::Int row = 0; row < rows.GetCount(); ++row)
		{
			// (An output feeds any number of inputs: only an input can be taken.)
			if (rows[row].side != side || rows[row].fresh || (side == ROWSIDE::INPUT && rows[row].wired) != (pass >= 2))
				continue;
			const SOCKET kind = rows[row].socket;
			if (pass % 2 == 0 ? kind == socket : side == ROWSIDE::INPUT ? AreSocketsCompatible(socket, kind) : AreSocketsCompatible(kind, socket))
				return row;
		}
	}
	return NOTOK;
}

maxon::Result<void> PlanDrop(const PanelGraph& graph, const maxon::BaseArray<RowRef>& from, const RowRef& target, WirePlan& plan)
{
	iferr_scope;
	if (graph.GetRow(target).side == ROWSIDE::OUTPUT)
	{
		for (const RowRef& input : from)
		{
			if (graph.CanConnect(target, input))
			{
				plan.add.Append(PanelWire{ target, input }) iferr_return;
			}
		}
		return maxon::OK;
	}
	const maxon::Int count = graph.nodes[target.node].rows.GetCount();
	RowRef next = target;
	for (const RowRef& output : from)
	{
		RowRef row = next;
		while (row.row < count && !(graph.CanConnect(output, row) && (row == target || !graph.GetRow(row).wired)))
			++row.row;
		// (One that finds no row leaves the row for the ones after it.)
		if (row.row >= count)
			continue;
		plan.add.Append(PanelWire{ output, row }) iferr_return;
		// (The place for new ones takes any number.)
		next = { row.node, graph.GetRow(row).fresh ? row.row : row.row + 1 };
		if (next.row >= count)
			break;
	}
	return maxon::OK;
}

maxon::Result<void> PlanConnect(const PanelGraph& graph, const maxon::BaseArray<RowRef>& rows, WirePlan& plan)
{
	iferr_scope;
	maxon::BaseArray<maxon::Bool> used;
	used.Resize(rows.GetCount()) iferr_return;
	for (const RowRef& input : rows)
	{
		if (graph.GetRow(input).side != ROWSIDE::INPUT)
			continue;
		maxon::Int chosen = NOTOK;
		for (maxon::Int i = 0; i < rows.GetCount(); ++i)
		{
			if (graph.GetRow(rows[i]).side != ROWSIDE::OUTPUT || !graph.CanConnect(rows[i], input))
				continue;
			if (chosen == NOTOK || (used[chosen] && !used[i]))
				chosen = i;
		}
		if (chosen == NOTOK)
			continue;
		used[chosen] = true;
		const PanelWire wire = { rows[chosen], input };
		if (FindWire(graph.wires, wire) == NOTOK)
		{
			plan.add.Append(wire) iferr_return;
		}
	}
	RemoveLoops(graph, plan) iferr_return;
	return maxon::OK;
}

// Whether a wire may be closed over a node that is taken out: the same kind of value goes on, or numbers and colours into each
// other. (A place on the texture would make no colour, though Blender would take the wire.)
static maxon::Bool Suits(SOCKET from, SOCKET to)
{
	auto isValue = [](SOCKET socket) { return socket == SOCKET::NUMBER || socket == SOCKET::INTEGER || socket == SOCKET::SWITCH || socket == SOCKET::COLOR; };
	return from == to || from == SOCKET::OTHER || to == SOCKET::OTHER || (isValue(from) && isValue(to));
}

// What comes into @p nodes at @p node from outside and suits an input of the kind @p socket; @p through gets the input it comes in by.
static RowRef FindFeed(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes, maxon::Int node, SOCKET socket, RowRef& through, maxon::Int depth = 0)
{
	for (maxon::Int row = 0; depth <= nodes.GetCount() && row < graph.nodes[node].rows.GetCount(); ++row)
	{
		const RowRef input = { node, row };
		if (graph.GetRow(input).side != ROWSIDE::INPUT || !graph.GetRow(input).wired)
			continue;
		const maxon::Int wire = graph.FindWireTo(input);
		if (wire == NOTOK)
			continue;
		const RowRef from = graph.wires[wire].from;
		if (Holds(nodes, from.node))
		{
			const RowRef deeper = FindFeed(graph, nodes, from.node, socket, through, depth + 1);
			if (deeper.IsValid())
				return deeper;
		}
		else if (Suits(graph.GetRow(from).socket, socket))
		{
			through = input;
			return from;
		}
	}
	return RowRef();
}

// The wires that go out of @p nodes, closed over them.
static maxon::Result<void> CloseOver(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes, WirePlan& plan, RowRef& through)
{
	iferr_scope;
	for (const PanelWire& wire : graph.wires)
	{
		if (!Holds(nodes, wire.from.node) || Holds(nodes, wire.to.node))
			continue;
		plan.remove.Append(wire) iferr_return;
		const RowRef feed = FindFeed(graph, nodes, wire.from.node, graph.GetRow(wire.to).socket, through);
		if (feed.IsValid())
		{
			plan.add.Append(PanelWire{ feed, wire.to }) iferr_return;
		}
	}
	return maxon::OK;
}

maxon::Result<void> PlanTakeOut(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes, WirePlan& plan)
{
	iferr_scope;
	RowRef through;
	CloseOver(graph, nodes, plan, through) iferr_return;
	for (const PanelWire& wire : graph.wires)
	{
		if (!Holds(nodes, wire.from.node) && Holds(nodes, wire.to.node))
		{
			plan.remove.Append(wire) iferr_return;
		}
	}
	return maxon::OK;
}

// The one node of @p nodes that no wire among them leaves; NOTOK when there are several (they are not one piece) or none.
static maxon::Int FindEnd(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes)
{
	maxon::Int end = NOTOK;
	for (const maxon::Int node : nodes)
	{
		maxon::Bool feeds = false;
		for (const PanelWire& wire : graph.wires)
			feeds = feeds || (wire.from.node == node && Holds(nodes, wire.to.node));
		if (feeds)
			continue;
		if (end != NOTOK)
			return NOTOK;
		end = node;
	}
	return end;
}

// The input of @p nodes a wire of the kind @p socket goes into: the one a line came in by before, else the best one of the nodes
// nothing among them feeds.
static RowRef FindWayIn(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes, SOCKET socket, const RowRef& before)
{
	if (before.IsValid() && AreSocketsCompatible(socket, graph.GetRow(before).socket))
		return before;
	RowRef best;
	for (const maxon::Int node : nodes)
	{
		maxon::Bool fed = false;
		for (const PanelWire& wire : graph.wires)
			fed = fed || (wire.to.node == node && Holds(nodes, wire.from.node));
		const maxon::Int row = fed ? NOTOK : FindFittingRow(graph, node, ROWSIDE::INPUT, socket);
		if (row != NOTOK && (!best.IsValid() || (graph.GetRow(best).socket != socket && graph.nodes[node].rows[row].socket == socket)))
			best = { node, row };
	}
	return best;
}

maxon::Result<maxon::Bool> PlanInsert(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes, const PanelWire& wire, WirePlan& plan)
{
	iferr_scope;
	const maxon::Int end = FindEnd(graph, nodes);
	if (end == NOTOK || Holds(nodes, wire.from.node) || Holds(nodes, wire.to.node))
		return false;
	RowRef through;
	CloseOver(graph, nodes, plan, through) iferr_return;
	const RowRef in = FindWayIn(graph, nodes, graph.GetRow(wire.from).socket, through);
	const RowRef out = { end, FindFittingRow(graph, end, ROWSIDE::OUTPUT, graph.GetRow(wire.to).socket) };
	if (!in.IsValid() || !out.IsValid())
	{
		plan.Reset();
		return false;
	}
	const maxon::Int closed = FindWire(plan.add, wire);
	if (closed != NOTOK)
	{
		plan.add.Erase(closed) iferr_return;
	}
	else
	{
		plan.remove.Append(wire) iferr_return;
	}
	plan.add.Append(PanelWire{ wire.from, in }) iferr_return;
	plan.add.Append(PanelWire{ out, wire.to }) iferr_return;
	// Put back where it was: nothing to do for a wire that is there already.
	for (maxon::Int i = plan.add.GetCount() - 1; i >= 0; --i)
	{
		if (FindWire(graph.wires, plan.add[i]) == NOTOK)
			continue;
		const maxon::Int gone = FindWire(plan.remove, plan.add[i]);
		if (gone != NOTOK)
		{
			plan.remove.Erase(gone) iferr_return;
		}
		plan.add.Erase(i) iferr_return;
	}
	const maxon::Int loops = RemoveLoops(graph, plan) iferr_return;
	if (loops == 0)
		return true;
	plan.Reset();
	return false;
}

maxon::Result<void> PlanStep(const PanelGraph& graph, const maxon::BaseArray<RowRef>& rows, maxon::Int direction, const RowFilter& usable, WirePlan& plan)
{
	iferr_scope;
	// The wires as they are while one after the other moves.
	maxon::BaseArray<PanelWire> wires;
	wires.CopyFrom(graph.wires) iferr_return;
	for (const RowRef& row : rows)
	{
		const maxon::Bool forward = graph.GetRow(row).side == ROWSIDE::OUTPUT;
		// Those at the far end of the way first: each makes room for the next one.
		maxon::BaseArray<maxon::Int> order;
		for (maxon::Int i = 0; i < wires.GetCount(); ++i)
		{
			if ((forward ? wires[i].from : wires[i].to) != row)
				continue;
			order.Append(i) iferr_return;
			for (maxon::Int k = order.GetCount() - 1; k > 0 && (wires[order[k]].to.row - wires[order[k - 1]].to.row) * direction > 0; --k)
				std::swap(order[k], order[k - 1]);
		}
		for (const maxon::Int index : order)
		{
			const PanelWire before = wires[index];
			RowRef at = forward ? before.to : before.from;
			const maxon::Int count = graph.nodes[at.node].rows.GetCount();
			for (at.row += direction; at.row >= 0 && at.row < count; at.row += direction)
			{
				const PanelWire moved = forward ? PanelWire{ row, at } : PanelWire{ at, row };
				const PanelRow& from = graph.GetRow(moved.from);
				const PanelRow& to = graph.GetRow(moved.to);
				if (from.side != ROWSIDE::OUTPUT || to.side != ROWSIDE::INPUT || from.fresh || to.fresh || !AreSocketsCompatible(from.socket, to.socket) || !usable(at))
					continue;
				if (forward && FindInput(wires, at) != NOTOK)
					continue;
				wires[index] = moved;
				plan.remove.Append(before) iferr_return;
				plan.add.Append(moved) iferr_return;
				break;
			}
		}
	}
	return maxon::OK;
}

maxon::Result<maxon::Int> RemoveLoops(const PanelGraph& graph, WirePlan& plan)
{
	iferr_scope;
	maxon::Int count = 0;
	for (maxon::Int i = 0; i < plan.add.GetCount();)
	{
		// The graph with the wires up to this one, without it.
		WirePlan before;
		before.remove.CopyFrom(plan.remove) iferr_return;
		for (maxon::Int k = 0; k < i; ++k)
		{
			before.add.Append(plan.add[k]) iferr_return;
		}
		maxon::BaseArray<PanelWire> wires;
		GetWiresAfter(graph, before, wires) iferr_return;
		// (What it replaces is gone too.)
		const maxon::Int replaced = FindInput(wires, plan.add[i].to);
		if (replaced != NOTOK)
		{
			wires.Erase(replaced) iferr_return;
		}
		if (!WiresReach(wires, graph.nodes.GetCount(), plan.add[i].to.node, plan.add[i].from.node))
		{
			++i;
			continue;
		}
		plan.add.Erase(i) iferr_return;
		++count;
	}
	return count;
}

} // namespace cyclesrender
