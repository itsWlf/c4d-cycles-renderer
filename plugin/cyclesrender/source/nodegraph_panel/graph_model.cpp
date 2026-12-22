// SPDX-License-Identifier: Apache-2.0
// The questions a graph answers by itself (graph_model.h).

#include "c4d.h"

#include "graph_model.h"

namespace cyclesrender
{

maxon::Int PanelGraph::FindNode(const maxon::String& key) const
{
	for (maxon::Int i = 0; i < nodes.GetCount(); ++i)
	{
		if (nodes[i].key == key)
			return i;
	}
	return NOTOK;
}

maxon::Int PanelGraph::FindWireTo(const RowRef& to) const
{
	for (maxon::Int i = 0; i < wires.GetCount(); ++i)
	{
		if (wires[i].to == to)
			return i;
	}
	return NOTOK;
}

maxon::Bool PanelGraph::Reaches(maxon::Int from, maxon::Int to) const
{
	if (from == to)
		return true;
	maxon::BaseArray<maxon::Bool> seen;
	maxon::BaseArray<maxon::Int> open;
	iferr (seen.Resize(nodes.GetCount()))
		return true;
	iferr (open.Append(from))
		return true;
	while (open.IsPopulated())
	{
		const maxon::Int node = open[open.GetCount() - 1];
		open.Resize(open.GetCount() - 1) iferr_ignore("An array is only made shorter.");
		for (const PanelWire& wire : wires)
		{
			if (wire.from.node != node || seen[wire.to.node])
				continue;
			if (wire.to.node == to)
				return true;
			seen[wire.to.node] = true;
			iferr (open.Append(wire.to.node))
				return true;
		}
	}
	return false;
}

maxon::Bool PanelGraph::CanConnect(const RowRef& a, const RowRef& b) const
{
	if (!a.IsValid() || !b.IsValid() || a.node == b.node)
		return false;
	const maxon::Bool forward = GetRow(a).side == ROWSIDE::OUTPUT;
	const RowRef& from = forward ? a : b;
	const RowRef& to = forward ? b : a;
	const PanelRow& output = GetRow(from);
	const PanelRow& input = GetRow(to);
	if (output.side != ROWSIDE::OUTPUT || input.side != ROWSIDE::INPUT || !AreSocketsCompatible(output.socket, input.socket))
		return false;
	return !Reaches(to.node, from.node);
}

maxon::Bool AreSocketsCompatible(SOCKET from, SOCKET to)
{
	if (from == SOCKET::NONE || to == SOCKET::NONE)
		return false;
	if (from == to || from == SOCKET::OTHER || to == SOCKET::OTHER)
		return true;
	return from != SOCKET::SHADER && to != SOCKET::SHADER && from != SOCKET::TEXT && to != SOCKET::TEXT;
}

maxon::Result<void> SplitOptions(const maxon::String& options, maxon::BaseArray<maxon::Tuple<maxon::String, maxon::String>>& pairs)
{
	iferr_scope;
	pairs.Reset();
	maxon::BaseArray<maxon::String> items;
	options.Split(";"_s, true, items) iferr_return;
	for (const maxon::String& item : items)
	{
		// (A third part is the version of Blender the option came with: nodespace/cycles_nodes.h.)
		maxon::BaseArray<maxon::String> parts;
		item.Split("|"_s, true, parts) iferr_return;
		if (parts.GetCount() < 2)
			continue;
		pairs.Append(maxon::Tuple<maxon::String, maxon::String>(parts[0], parts[1])) iferr_return;
	}
	return maxon::OK;
}

} // namespace cyclesrender
