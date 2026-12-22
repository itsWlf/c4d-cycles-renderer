// SPDX-License-Identifier: Apache-2.0
// The made-up graph of the node graph panel (synthetic_graph.h). Reading order: the three kinds of node, the graph, the edits.

#include "c4d.h"

#include "synthetic_graph.h"

namespace cyclesrender
{

// The distance of two columns and of two nodes in one, in the canvas's units: closer than a person would put them.
static const maxon::Float COLUMN = 300.0;
static const maxon::Float SPACING = 40.0;

static maxon::Result<PanelRow*> AddRow(PanelNode& node, const maxon::Char* id, const maxon::Char* label, ROWSIDE side, SOCKET socket, CONTROL control)
{
	iferr_scope;
	PanelRow row;
	row.id = maxon::String(id);
	row.label = maxon::String(label);
	row.side = side;
	row.socket = socket;
	row.control = control;
	node.rows.Append(std::move(row)) iferr_return;
	return &node.rows[node.rows.GetCount() - 1];
}

static maxon::Result<void> AddFactor(PanelNode& node, const maxon::Char* id, const maxon::Char* label, maxon::Float value)
{
	iferr_scope;
	PanelRow* const row = AddRow(node, id, label, ROWSIDE::INPUT, SOCKET::NUMBER, CONTROL::NUMBER) iferr_return;
	row->number = value;
	row->slider = true;
	row->step = 0.01;
	return maxon::OK;
}

// A shader with a slider in most rows and closed sections, like the Principled BSDF.
static maxon::Result<void> MakeShader(PanelNode& node, maxon::Int seed)
{
	iferr_scope;
	node.title = "Principled BSDF"_s;
	node.tag = NODETAG::SHADER;
	AddRow(node, "out.bsdf", "BSDF", ROWSIDE::OUTPUT, SOCKET::SHADER, CONTROL::NONE) iferr_return;
	PanelRow* const color = AddRow(node, "in.base_color", "Base Color", ROWSIDE::INPUT, SOCKET::COLOR, CONTROL::COLOR) iferr_return;
	color->vector = maxon::Vector(0.8, 0.3, 0.1);
	AddFactor(node, "in.metallic", "Metallic", 0.0) iferr_return;
	AddFactor(node, "in.roughness", "Roughness", maxon::Float(seed % 11) / 10.0) iferr_return;
	PanelRow* const ior = AddRow(node, "in.ior", "IOR", ROWSIDE::INPUT, SOCKET::NUMBER, CONTROL::NUMBER) iferr_return;
	ior->number = 1.5;
	ior->step = 0.1;
	AddFactor(node, "in.alpha", "Alpha", 1.0) iferr_return;
	AddRow(node, "in.thin_wall", "Thin Wall", ROWSIDE::INPUT, SOCKET::SWITCH, CONTROL::SWITCH) iferr_return;
	AddRow(node, "in.normal", "Normal", ROWSIDE::INPUT, SOCKET::VECTOR, CONTROL::NONE) iferr_return;
	static const maxon::Char* const SECTIONS[] = { "Diffuse", "Subsurface", "Specular", "Transmission", "Coat", "Sheen", "Emission", "Thin Film" };
	for (const maxon::Char* title : SECTIONS)
	{
		PanelSection section;
		section.id = maxon::String(title);
		section.title = maxon::String(title);
		node.sections.Append(std::move(section)) iferr_return;
		AddFactor(node, title, title, 0.5) iferr_return;
		node.rows[node.rows.GetCount() - 1].section = node.sections.GetCount() - 1;
	}
	return maxon::OK;
}

// A texture: a drop-down and numbers.
static maxon::Result<void> MakeTexture(PanelNode& node, maxon::Int seed)
{
	iferr_scope;
	node.title = "Noise Texture"_s;
	node.tag = NODETAG::TEXTURE;
	AddRow(node, "out.fac", "Factor", ROWSIDE::OUTPUT, SOCKET::NUMBER, CONTROL::NONE) iferr_return;
	AddRow(node, "out.color", "Color", ROWSIDE::OUTPUT, SOCKET::COLOR, CONTROL::NONE) iferr_return;
	PanelRow* const dimensions = AddRow(node, "prop.dimensions", "Dimensions", ROWSIDE::SETTING, SOCKET::NONE, CONTROL::OPTION) iferr_return;
	dimensions->options = "2D|2D;3D|3D;4D|4D"_s;
	dimensions->text = "3D"_s;
	AddRow(node, "in.vector", "Vector", ROWSIDE::INPUT, SOCKET::VECTOR, CONTROL::NONE) iferr_return;
	PanelRow* const scale = AddRow(node, "in.scale", "Scale", ROWSIDE::INPUT, SOCKET::NUMBER, CONTROL::NUMBER) iferr_return;
	scale->number = 1.0 + maxon::Float(seed % 9);
	AddFactor(node, "in.roughness", "Roughness", 0.5) iferr_return;
	AddFactor(node, "in.distortion", "Distortion", 0.0) iferr_return;
	return maxon::OK;
}

// A converter: a drop-down, a switch, two numbers.
static maxon::Result<void> MakeMath(PanelNode& node, maxon::Int seed)
{
	iferr_scope;
	node.title = "Math"_s;
	node.tag = NODETAG::CONVERTER;
	AddRow(node, "out.value", "Value", ROWSIDE::OUTPUT, SOCKET::NUMBER, CONTROL::NONE) iferr_return;
	PanelRow* const operation = AddRow(node, "prop.operation", "Operation", ROWSIDE::SETTING, SOCKET::NONE, CONTROL::OPTION) iferr_return;
	operation->options = "ADD|Add;MULTIPLY|Multiply"_s;
	operation->text = seed % 2 ? "ADD"_s : "MULTIPLY"_s;
	AddRow(node, "prop.use_clamp", "Clamp", ROWSIDE::SETTING, SOCKET::NONE, CONTROL::SWITCH) iferr_return;
	AddFactor(node, "in.value", "Value", 0.5) iferr_return;
	AddFactor(node, "in.value_001", "Value", 0.25) iferr_return;
	return maxon::OK;
}

static maxon::Result<void> MakeNode(PanelNode& node, maxon::Int seed)
{
	const maxon::Int kind = seed % 5;
	if (kind == 0)
		return MakeShader(node, seed);
	return kind < 3 ? MakeTexture(node, seed) : MakeMath(node, seed);
}

maxon::Result<void> SyntheticGraph::Make(maxon::Int nodes, maxon::Int wires)
{
	iferr_scope;
	_graph = PanelGraph();
	_graph.name = FormatString("@ nodes, @ wires", nodes, wires);
	const maxon::Int rows = maxon::Max(maxon::Int(maxon::Sqrt(maxon::Float(nodes) * 0.6) + 0.5), maxon::Int(1));
	maxon::Float y = 0.0;
	for (maxon::Int i = 0; i < nodes; ++i)
	{
		PanelNode node;
		// The kinds change from column to column too, so that neighbours can be wired.
		MakeNode(node, i + i / rows) iferr_return;
		node.key = maxon::String::IntToString(i);
		if (i % rows == 0)
			y = 0.0;
		node.x = maxon::Float(i / rows) * COLUMN;
		node.y = y;
		y += 80.0 + 29.0 * maxon::Float(node.rows.GetCount()) + SPACING;
		_graph.nodes.Append(std::move(node)) iferr_return;
	}
	// Each wire: the next node with a free input, fed by a node of the column before it.
	maxon::Int made = 0;
	for (maxon::Int round = 0; round < 64 && made < wires; ++round)
	{
		for (maxon::Int to = rows; to < nodes && made < wires; ++to)
		{
			const maxon::Int from = to - rows + (round * 3 + to) % 5 - 2;
			if (from < 0 || from / rows >= to / rows)
				continue;
			PanelWire wire;
			wire.from.node = from;
			wire.from.row = round % 2 && _graph.nodes[from].rows[1].side == ROWSIDE::OUTPUT ? 1 : 0;
			wire.to.node = to;
			const maxon::BaseArray<PanelRow>& targets = _graph.nodes[to].rows;
			for (maxon::Int row = 0; row < targets.GetCount() && wire.to.row == NOTOK; ++row)
			{
				if (targets[row].side == ROWSIDE::INPUT && !targets[row].wired && targets[row].section == NOTOK &&
						AreSocketsCompatible(_graph.GetRow(wire.from).socket, targets[row].socket))
					wire.to.row = row;
			}
			if (wire.to.row == NOTOK)
				continue;
			_graph.nodes[from].rows[wire.from.row].wired = true;
			_graph.nodes[to].rows[wire.to.row].wired = true;
			_graph.wires.Append(wire) iferr_return;
			++made;
		}
	}
	return maxon::OK;
}

maxon::Result<void> SyntheticGraph::Load(PanelGraph& graph)
{
	iferr_scope;
	graph = PanelGraph();
	graph.name = _graph.name;
	graph.wires.CopyFrom(_graph.wires) iferr_return;
	for (const PanelNode& node : _graph.nodes)
	{
		PanelNode copy;
		copy.key = node.key;
		copy.title = node.title;
		copy.tag = node.tag;
		copy.x = node.x;
		copy.y = node.y;
		copy.rows.CopyFrom(node.rows) iferr_return;
		copy.sections.CopyFrom(node.sections) iferr_return;
		graph.nodes.Append(std::move(copy)) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> SyntheticGraph::MoveNodes(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes)
{
	for (const maxon::Int node : nodes)
	{
		_graph.nodes[node].x = graph.nodes[node].x;
		_graph.nodes[node].y = graph.nodes[node].y;
	}
	return maxon::OK;
}

maxon::Result<void> SyntheticGraph::SetValue(const PanelGraph& graph, const RowRef& row)
{
	_graph.nodes[row.node].rows[row.row] = graph.GetRow(row);
	return maxon::OK;
}

maxon::Result<void> SyntheticGraph::ChangeWires(const PanelGraph& graph, const maxon::BaseArray<PanelWire>& remove, const maxon::BaseArray<PanelWire>& add)
{
	iferr_scope;
	maxon::BaseArray<PanelWire> wires;
	for (const PanelWire& wire : _graph.wires)
	{
		maxon::Bool stays = true;
		for (const PanelWire& gone : remove)
			stays = stays && !(gone.from == wire.from && gone.to == wire.to);
		for (const PanelWire& added : add)
			stays = stays && added.to != wire.to;
		if (stays)
		{
			wires.Append(wire) iferr_return;
		}
	}
	for (const PanelWire& added : add)
	{
		wires.Append(added) iferr_return;
	}
	_graph.wires = std::move(wires);
	for (PanelNode& node : _graph.nodes)
	{
		for (PanelRow& row : node.rows)
			row.wired = false;
	}
	for (const PanelWire& wire : _graph.wires)
	{
		_graph.nodes[wire.from.node].rows[wire.from.row].wired = true;
		_graph.nodes[wire.to.node].rows[wire.to.row].wired = true;
	}
	return maxon::OK;
}

maxon::Result<void> SyntheticGraph::GetAddable(const SOCKET* match, ROWSIDE side, maxon::BaseArray<AddableNode>& nodes) const
{
	return maxon::OK;
}

maxon::Result<void> SyntheticGraph::AddNode(const PanelGraph& graph, const maxon::String& id, maxon::Float x, maxon::Float y, const RowRef& wireFrom, const maxon::BaseArray<PanelWire>& remove)
{
	return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, "nothing can be added to a made-up graph"_s);
}

} // namespace cyclesrender
