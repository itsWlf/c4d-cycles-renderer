// SPDX-License-Identifier: Apache-2.0
// The graph of a Cycles material for the node graph panel (material_graph.h). Reading order: a node's rows, the places, the
// wires, then the edits.

#include "c4d.h"
#include "maxon/datadescription_nodes.h"
#include "maxon/derived_nodeattributes.h"
#include "maxon/graph.h"
#include "maxon/graph_helper.h"
#include "maxon/node_undo.h"
#include "maxon/url.h"

#include "../nodespace/cycles_nodes.h"
#include "../nodespace/node_place.h"
#include "../sdk_compat.h"
#include "graph_layout.h"
#include "material_graph.h"
#include "node_descriptions.h"

namespace cyclesrender
{

// The Node Editor's units to the panel's: its nodes are 128 wide and 158 apart at least, the panel's 200 wide.
static const maxon::Float PLACE_SCALE = 1.6;

// The distances of nodes nobody has placed yet.
static const maxon::Float COLUMN_WIDTH = 300.0;
static const maxon::Float ROW_SPACE = 60.0;

maxon::Bool HasCyclesGraph(const cinema::BaseMaterial* material)
{
	return material && material->GetType() == Mmaterial && static_cast<const cinema::NodeMaterial*>(material)->HasSpace(maxon::Id(CYCLES_NODESPACE_ID));
}

MaterialGraph::MaterialGraph(cinema::BaseMaterial* material)
{
	if (_material)
		_material->SetLink(material);
}

cinema::BaseMaterial* MaterialGraph::GetMaterial() const
{
	cinema::BaseDocument* const doc = cinema::GetActiveDocument();
	return _material && doc ? static_cast<cinema::BaseMaterial*>(_material->GetLink(doc, Mbase)) : nullptr;
}

maxon::Result<maxon::nodes::NodesGraphModelRef> MaterialGraph::GetModel() const
{
	iferr_scope;
	cinema::BaseMaterial* const material = GetMaterial();
	if (!HasCyclesGraph(material))
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "the material is gone"_s);
	const maxon::nodes::NodesGraphModelRef model = static_cast<cinema::NodeMaterial*>(material)->GetGraph(maxon::Id(CYCLES_NODESPACE_ID)) iferr_return;
	if (!model)
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "the material has no graph"_s);
	return model;
}

maxon::Bool MaterialGraph::HasChanged() const
{
	iferr (const maxon::nodes::NodesGraphModelRef model = GetModel())
		return false;
	return model.GetModificationStamp() != _stamp;
}

// ---- A node ----------------------------------------------------------------------------------------------------------

static maxon::Result<maxon::Id> MakeId(const maxon::String& text)
{
	iferr_scope;
	maxon::Id id;
	id.Init(text) iferr_return;
	return id;
}

static SOCKET SocketOfKind(maxon::Char kind)
{
	switch (kind)
	{
		case 's': return SOCKET::SHADER;
		case 'c': return SOCKET::COLOR;
		case 'v': return SOCKET::VECTOR;
		case 'f': return SOCKET::NUMBER;
		case 'i': return SOCKET::INTEGER;
		case 'b': return SOCKET::SWITCH;
		case 't': return SOCKET::TEXT;
		default: return SOCKET::OTHER;
	}
}

static NODETAG TagOf(const maxon::Char* tag)
{
	static const maxon::Char* const NAMES[] = { "SHADER", "TEXTURE", "INPUT", "OUTPUT", "COLOR", "VECTOR", "CONVERTER" };
	const maxon::CString wanted(tag);
	for (maxon::Int i = 0; i < SIZEOF(NAMES) / SIZEOF(NAMES[0]); ++i)
	{
		if (wanted == maxon::CString(NAMES[i]))
			return NODETAG(i);
	}
	return NODETAG::CONVERTER;
}

// Reads the value of @p port into @p row, whose control says of what kind it is and whose value is the default.
static maxon::Result<void> ReadValue(const maxon::GraphNode& port, PanelRow& row)
{
	iferr_scope;
	if (!port.IsValid())
		return maxon::OK;
	switch (row.control)
	{
		case CONTROL::NUMBER:
			if (row.whole)
			{
				const maxon::Int whole = port.GetEffectivePortValue<maxon::Int>().GetValueOr(maxon::Int(row.number)) iferr_return;
				row.number = maxon::Float(whole);
			}
			else
			{
				row.number = port.GetEffectivePortValue<maxon::Float>().GetValueOr(row.number) iferr_return;
			}
			break;
		case CONTROL::SWITCH:
		{
			const maxon::Bool on = port.GetEffectivePortValue<maxon::Bool>().GetValueOr(row.number != 0.0) iferr_return;
			row.number = on ? 1.0 : 0.0;
			break;
		}
		case CONTROL::OPTION:
		{
			const maxon::Id fallback = MakeId(row.text) iferr_return;
			const maxon::Id chosen = port.GetEffectivePortValue<maxon::Id>().GetValueOr(fallback) iferr_return;
			row.text = chosen.ToString();
			break;
		}
		case CONTROL::COLOR:
		{
			const maxon::Color color = port.GetEffectivePortValue<maxon::Color>().GetValueOr(maxon::Color(row.vector.x, row.vector.y, row.vector.z)) iferr_return;
			row.vector = maxon::Vector(color.r, color.g, color.b);
			break;
		}
		case CONTROL::VECTOR:
			row.vector = port.GetEffectivePortValue<maxon::Vector>().GetValueOr(row.vector) iferr_return;
			break;
		case CONTROL::TEXT:
			row.text = port.GetEffectivePortValue<maxon::String>().GetValueOr(row.text) iferr_return;
			break;
		case CONTROL::NONE:
			break;
	}
	return maxon::OK;
}

// Blender shows no value for these vectors: unwired they mean the surface's own.
static maxon::Bool IsImpliedVector(const maxon::String& label)
{
	return label == "Vector"_s || label == "Displacement"_s || label.Find("Normal"_s, nullptr) || label.Find("Tangent"_s, nullptr);
}

static PanelRow SocketRow(const CyclesSocket& socket, ROWSIDE side)
{
	PanelRow row;
	row.id = maxon::String(socket.port);
	row.label = maxon::String(socket.label);
	row.side = side;
	row.socket = SocketOfKind(socket.kind);
	row.number = socket.value[0];
	row.vector = maxon::Vector(socket.value[0], socket.value[1], socket.value[2]);
	row.text = maxon::String(socket.text);
	row.whole = socket.kind == 'i';
	if (side == ROWSIDE::INPUT)
	{
		switch (socket.kind)
		{
			case 'f':
			case 'i': row.control = CONTROL::NUMBER; break;
			case 'b': row.control = CONTROL::SWITCH; break;
			case 'c': row.control = CONTROL::COLOR; break;
			case 'v': row.control = IsImpliedVector(row.label) ? CONTROL::NONE : CONTROL::VECTOR; break;
			default: break;   // a shader has no value; a text is only named
		}
	}
	return row;
}

static PanelRow SettingRow(const CyclesProperty& property)
{
	PanelRow row;
	row.id = maxon::String(property.port);
	row.label = maxon::String(property.label);
	row.number = property.number;
	row.text = maxon::String(property.text);
	row.whole = property.kind == 'i';
	switch (property.kind)
	{
		case 'e':
			row.control = CONTROL::OPTION;
			row.options = maxon::String(property.items);
			break;
		case 'b': row.control = CONTROL::SWITCH; break;
		case 'i':
		case 'f': row.control = CONTROL::NUMBER; break;
		case 'c':
		case 'v':
			row.control = property.kind == 'c' ? CONTROL::COLOR : CONTROL::VECTOR;
			row.vector = GetCyclesPropertyVector(property);
			break;
		case 't': row.control = CONTROL::TEXT; break;
		default: break;   // a curve, a file (read below), an object: only named
	}
	return row;
}

// "group.thin_film" as "Thin Film", as tools/make_nodes.py makes the id from the title.
static maxon::String SectionTitle(const maxon::String& group)
{
	if (group == "group.material"_s)
		return "Material Settings"_s;
	maxon::String title;
	maxon::Bool start = true;
	for (maxon::Int i = 6; i < group.GetLength(); ++i)
	{
		const maxon::String sign = group.GetPart(i, 1);
		title += sign == "_"_s ? " "_s : start ? sign.ToUpper() : sign;
		start = sign == "_"_s;
	}
	return title;
}

// Puts @p row into the section the description has it in, and gives a number its slider.
static maxon::Result<void> DescribeRow(const NodeDescription& description, const PortDescription* port, PanelRow& row, PanelNode& entry)
{
	iferr_scope;
	if (!port)
		return maxon::OK;
	row.slider = port->slider;
	row.low = port->low;
	row.high = port->high;
	row.step = port->step;
	for (const GroupDescription& group : description.groups)
	{
		if (group.id != port->group)
			continue;
		if (entry.sections.IsEmpty() || entry.sections[entry.sections.GetCount() - 1].id != group.id)
		{
			PanelSection section;
			section.id = group.id;
			section.title = SectionTitle(group.id);
			// (The Material Output's settings are a tab in the Attribute Manager, which has no open state: closed here.)
			section.open = group.open && group.id != "group.material"_s;
			entry.sections.Append(std::move(section)) iferr_return;
		}
		row.section = entry.sections.GetCount() - 1;
	}
	return maxon::OK;
}

// A node of the table: outputs, settings, inputs, as on Blender's; a node without inputs has its settings first (the mockup).
maxon::Result<void> MaterialGraph::ReadKnownNode(const maxon::GraphNode& node, const CyclesNode& definition, PanelNode& entry) const
{
	iferr_scope;
	entry.tag = TagOf(definition.tag);
	const NodeDescription& description = GetNodeDescription(definition.asset);
	const maxon::GraphNode inputs = node.GetInputs() iferr_return;

	maxon::BaseArray<PanelRow> settings;
	maxon::HashMap<maxon::String, maxon::String> values;
	for (maxon::Int i = 0; i < definition.propertyCount; ++i)
	{
		const CyclesProperty& property = definition.properties[i];
		PanelRow row = SettingRow(property);
		const maxon::Id id = MakeId(row.id) iferr_return;
		const maxon::GraphNode port = inputs.FindChild(id) iferr_return;
		ReadValue(port, row) iferr_return;
		if (property.kind == 'u')
		{
			row.control = CONTROL::TEXT;
			if (port.IsValid())
			{
				const maxon::Url file = port.GetEffectivePortValue<maxon::Url>().GetValueOr(maxon::Url()) iferr_return;
				row.text = file.IsPopulated() ? file.GetName() : maxon::String();
			}
		}
		values.Insert(row.id, row.control == CONTROL::SWITCH ? (row.number != 0.0 ? "1"_s : "0"_s) : row.text) iferr_return;
		settings.Append(std::move(row)) iferr_return;
	}

	auto addSettings = [&](maxon::Bool material) -> maxon::Result<void>
	{
		iferr_scope;
		for (PanelRow& row : settings)
		{
			const PortDescription* const port = description.FindPort(row.id);
			if ((port && port->group == "group.material"_s) != material || (port && !IsConditionMet(port->show, values)))
				continue;
			DescribeRow(description, port, row, entry) iferr_return;
			entry.rows.Append(std::move(row)) iferr_return;
		}
		return maxon::OK;
	};
	auto addSockets = [&](const CyclesSocket* sockets, maxon::Int count, ROWSIDE side) -> maxon::Result<void>
	{
		iferr_scope;
		for (maxon::Int i = 0; i < count; ++i)
		{
			const maxon::Bool shown = IsCyclesSocketShown(node, definition, sockets[i]) iferr_return;
			if (!shown)
				continue;
			PanelRow row = SocketRow(sockets[i], side);
			if (side == ROWSIDE::INPUT)
			{
				const maxon::Id id = MakeId(row.id) iferr_return;
				const maxon::GraphNode port = inputs.FindChild(id) iferr_return;
				ReadValue(port, row) iferr_return;
				DescribeRow(description, description.FindPort(row.id), row, entry) iferr_return;
			}
			entry.rows.Append(std::move(row)) iferr_return;
		}
		return maxon::OK;
	};
	if (definition.inputCount == 0)
	{
		addSettings(false) iferr_return;
	}
	addSockets(definition.outputs, definition.outputCount, ROWSIDE::OUTPUT) iferr_return;
	if (definition.inputCount > 0)
	{
		addSettings(false) iferr_return;
	}
	addSockets(definition.inputs, definition.inputCount, ROWSIDE::INPUT) iferr_return;
	// The material's own settings last, in their closed section.
	return addSettings(true);
}

maxon::Result<void> MaterialGraph::ReadNode(const maxon::GraphNode& node, PanelNode& entry) const
{
	iferr_scope;
	entry.key = node.GetPath().ToString();
	entry.title = OptOrDefault(node.GetValue<decltype(maxon::EffectiveName)>()) iferr_return;
	const maxon::IdAndVersion asset = OptOrDefault(node.GetValue<decltype(maxon::nodes::AssetId)>()) iferr_return;
	const CyclesNode* const definition = FindCyclesNode(asset.Get<0>());
	if (definition)
	{
		if (entry.title.IsEmpty())
			entry.title = maxon::String(definition->label);
		return ReadKnownNode(node, *definition, entry);
	}
	// A group, a Wire Rerouter, a node of another space: the ports it has.
	entry.tag = NODETAG::GROUP;
	if (entry.title.IsEmpty())
		entry.title = "Folder"_s;
	for (const ROWSIDE side : { ROWSIDE::OUTPUT, ROWSIDE::INPUT })
	{
		const maxon::GraphNode list = (side == ROWSIDE::OUTPUT ? node.GetOutputs() : node.GetInputs()) iferr_return;
		list.GetChildren([&](const maxon::GraphNode& port) -> maxon::Result<maxon::Bool>
			{
				iferr_scope;
				PanelRow row;
				row.id = port.GetId().ToString();
				row.label = OptOrDefault(port.GetValue<decltype(maxon::EffectiveName)>()) iferr_return;
				if (row.label.IsEmpty())
					row.label = row.id;
				row.side = side;
				row.socket = SOCKET::OTHER;
				entry.rows.Append(std::move(row)) iferr_return;
				return true;
			}, maxon::NODE_KIND::PORT_MASK) iferr_return;
	}
	return maxon::OK;
}

// ---- The graph -------------------------------------------------------------------------------------------------------

maxon::Result<void> MaterialGraph::ReadWires(const maxon::nodes::NodesGraphModelRef& model, PanelGraph& graph) const
{
	iferr_scope;
	maxon::HashMap<maxon::String, maxon::Int> indices;
	for (maxon::Int i = 0; i < graph.nodes.GetCount(); ++i)
	{
		indices.Insert(graph.nodes[i].key, i) iferr_return;
	}
	for (maxon::Int i = 0; i < graph.nodes.GetCount(); ++i)
	{
		const maxon::GraphNode node = FindNode(model, i) iferr_return;
		const maxon::GraphNode inputs = node.GetInputs() iferr_return;
		for (maxon::Int row = 0; row < graph.nodes[i].rows.GetCount(); ++row)
		{
			if (graph.nodes[i].rows[row].side != ROWSIDE::INPUT)
				continue;
			const maxon::Id id = MakeId(graph.nodes[i].rows[row].id) iferr_return;
			const maxon::GraphNode port = inputs.FindChild(id) iferr_return;
			if (!port.IsValid())
				continue;
			maxon::GraphNode source;
			port.GetConnections(maxon::PORT_DIR::INPUT, [&source](const maxon::GraphConnection& connection) -> maxon::Result<maxon::Bool>
				{
					source = connection.first;
					return false;
				}) iferr_return;
			if (!source.IsValid())
				continue;
			const maxon::GraphNode owner = source.GetAncestor(maxon::NODE_KIND::NODE) iferr_return;
			const maxon::Int* const from = indices.FindValue(owner.GetPath().ToString());
			if (!from)
				continue;
			const maxon::String output = source.GetId().ToString();
			for (maxon::Int k = 0; k < graph.nodes[*from].rows.GetCount(); ++k)
			{
				PanelRow& entry = graph.nodes[*from].rows[k];
				if (entry.side != ROWSIDE::OUTPUT || entry.id != output)
					continue;
				entry.wired = true;
				graph.nodes[i].rows[row].wired = true;
				graph.wires.Append(PanelWire{ { *from, k }, { i, row } }) iferr_return;
			}
		}
	}
	return maxon::OK;
}

// Arranges the nodes that hold no place: columns by the longest way to a node that feeds nothing, right to left, left of or
// below what has a place.
static maxon::Result<void> Arrange(PanelGraph& graph, const maxon::BaseArray<maxon::Bool>& placed)
{
	iferr_scope;
	const maxon::Int count = graph.nodes.GetCount();
	maxon::BaseArray<maxon::Int> depth;
	depth.Resize(count) iferr_return;
	for (maxon::Int round = 0; round < count; ++round)
	{
		maxon::Bool moved = false;
		for (const PanelWire& wire : graph.wires)
		{
			if (depth[wire.from.node] > depth[wire.to.node])
				continue;
			depth[wire.from.node] = depth[wire.to.node] + 1;
			moved = true;
		}
		if (!moved)
			break;
	}
	maxon::Float below = 0.0;
	maxon::Int deepest = 0;
	for (maxon::Int i = 0; i < count; ++i)
	{
		deepest = maxon::Max(deepest, depth[i]);
		if (!placed[i])
			continue;
		NodeLayout layout;
		LayoutNode(graph.nodes[i], layout) iferr_return;
		below = maxon::Max(below, graph.nodes[i].y + layout.height + 2.0 * ROW_SPACE);
	}
	for (maxon::Int column = 0; column <= deepest; ++column)
	{
		maxon::Float y = below;
		for (maxon::Int i = 0; i < count; ++i)
		{
			if (placed[i] || depth[i] != column)
				continue;
			NodeLayout layout;
			LayoutNode(graph.nodes[i], layout) iferr_return;
			graph.nodes[i].x = -maxon::Float(column) * COLUMN_WIDTH;
			graph.nodes[i].y = y;
			y += layout.height + ROW_SPACE;
		}
	}
	return maxon::OK;
}

maxon::Result<void> MaterialGraph::Load(PanelGraph& graph)
{
	iferr_scope;
	graph = PanelGraph();
	_paths.Reset();
	_placed.Reset();
	const maxon::nodes::NodesGraphModelRef model = GetModel() iferr_return;
	_stamp = model.GetModificationStamp();
	graph.name = GetMaterial()->GetName();
	maxon::Bool missing = false;
	model.GetViewRoot().GetChildren([&](const maxon::GraphNode& node) -> maxon::Result<maxon::Bool>
		{
			iferr_scope;
			PanelNode entry;
			ReadNode(node, entry) iferr_return;
			const maxon::Bool placed = GetNodePlace(node, entry.x, entry.y);
			entry.x *= PLACE_SCALE;
			entry.y *= PLACE_SCALE;
			missing = missing || !placed;
			_paths.Append(node.GetPath()) iferr_return;
			_placed.Append(placed) iferr_return;
			graph.nodes.Append(std::move(entry)) iferr_return;
			return true;
		}, maxon::NODE_KIND::NODE) iferr_return;
	ReadWires(model, graph) iferr_return;
	if (missing)
	{
		Arrange(graph, _placed) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<maxon::GraphNode> MaterialGraph::FindNode(const maxon::nodes::NodesGraphModelRef& model, maxon::Int node) const
{
	const maxon::GraphNode found = model.GetNode(_paths[node]);
	if (!found.IsValid())
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "the node is gone"_s);
	return found;
}

maxon::Result<maxon::GraphNode> MaterialGraph::FindPort(const maxon::nodes::NodesGraphModelRef& model, const PanelGraph& graph, const RowRef& ref) const
{
	iferr_scope;
	const PanelRow& row = graph.GetRow(ref);
	const maxon::GraphNode node = FindNode(model, ref.node) iferr_return;
	const maxon::GraphNode list = (row.side == ROWSIDE::OUTPUT ? node.GetOutputs() : node.GetInputs()) iferr_return;
	const maxon::Id id = MakeId(row.id) iferr_return;
	const maxon::GraphNode port = list.FindChild(id) iferr_return;
	if (!port.IsValid())
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, FormatString("the node has no port @", row.id));
	return port;
}

// ---- The edits -------------------------------------------------------------------------------------------------------

template <typename EDIT> maxon::Result<void> MaterialGraph::Change(EDIT&& edit)
{
	iferr_scope;
	const maxon::nodes::NodesGraphModelRef model = GetModel() iferr_return;
	cinema::BaseMaterial* const material = GetMaterial();
	cinema::BaseDocument* const doc = material->GetDocument();
	// The document's own step around the whole edit; the graph makes none of its own.
	maxon::DataDictionary userData;
	userData.Set(maxon::nodes::UndoMode, maxon::nodes::UNDO_MODE::NONE) iferr_return;
	doc->StartUndo();
	doc->AddUndo(cinema::UNDOTYPE::CHANGE, material);
	finally
	{
		doc->EndUndo();
		cinema::EventAdd();
	};
	maxon::GraphTransaction transaction = model.BeginTransaction(userData) iferr_return;
	edit(model) iferr_return;
	transaction.Commit(userData) iferr_return;
	return maxon::OK;
}

maxon::Result<void> MaterialGraph::MoveNodes(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes)
{
	return Change([&](const maxon::nodes::NodesGraphModelRef& model) -> maxon::Result<void>
		{
			iferr_scope;
			for (maxon::Int i = 0; i < graph.nodes.GetCount(); ++i)
			{
				// A node without a place gets the one it is shown at too, or it would jump when the graph is read again.
				maxon::Bool stored = !_placed[i];
				for (const maxon::Int moved : nodes)
					stored = stored || moved == i;
				if (!stored)
					continue;
				const maxon::GraphNode node = FindNode(model, i) iferr_return;
				if (!SetNodePlace(node, graph.nodes[i].x / PLACE_SCALE, graph.nodes[i].y / PLACE_SCALE))
					return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "the node's place could not be stored"_s);
			}
			return maxon::OK;
		});
}

maxon::Result<void> MaterialGraph::SetValue(const PanelGraph& graph, const RowRef& ref)
{
	return Change([&](const maxon::nodes::NodesGraphModelRef& model) -> maxon::Result<void>
		{
			iferr_scope;
			const PanelRow& row = graph.GetRow(ref);
			const maxon::GraphNode port = FindPort(model, graph, ref) iferr_return;
			switch (row.control)
			{
				case CONTROL::NUMBER:
					if (row.whole)
					{
						port.SetPortValue(maxon::Int(row.number)) iferr_return;
					}
					else
					{
						port.SetPortValue(maxon::Float(row.number)) iferr_return;
					}
					break;
				case CONTROL::SWITCH:
					port.SetPortValue(maxon::Bool(row.number != 0.0)) iferr_return;
					break;
				case CONTROL::OPTION:
				{
					const maxon::Id option = MakeId(row.text) iferr_return;
					port.SetPortValue(option) iferr_return;
					break;
				}
				case CONTROL::COLOR:
					port.SetPortValue(maxon::Color(row.vector.x, row.vector.y, row.vector.z)) iferr_return;
					break;
				default:
					return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, "this value cannot be changed here"_s);
			}
			return maxon::OK;
		});
}

maxon::Result<void> MaterialGraph::ChangeWires(const PanelGraph& graph, const maxon::BaseArray<PanelWire>& remove, const maxon::BaseArray<PanelWire>& add)
{
	return Change([&](const maxon::nodes::NodesGraphModelRef& model) -> maxon::Result<void>
		{
			iferr_scope;
			for (const PanelWire& wire : remove)
			{
				const maxon::GraphNode to = FindPort(model, graph, wire.to) iferr_return;
				to.RemoveConnections(maxon::PORT_DIR::INPUT) iferr_return;
			}
			for (const PanelWire& wire : add)
			{
				const maxon::GraphNode from = FindPort(model, graph, wire.from) iferr_return;
				const maxon::GraphNode to = FindPort(model, graph, wire.to) iferr_return;
				// An input takes one wire: the new one replaces the old.
				to.RemoveConnections(maxon::PORT_DIR::INPUT) iferr_return;
				from.Connect(to) iferr_return;
			}
			return maxon::OK;
		});
}

// The first socket of a node on @p side that a wire from @p socket fits: one of the same kind before one that converts.
static const CyclesSocket* FindFitting(const CyclesNode& node, SOCKET socket, ROWSIDE side)
{
	const CyclesSocket* const sockets = side == ROWSIDE::INPUT ? node.inputs : node.outputs;
	const maxon::Int count = side == ROWSIDE::INPUT ? node.inputCount : node.outputCount;
	for (maxon::Int pass = 0; pass < 2; ++pass)
	{
		for (maxon::Int i = 0; i < count; ++i)
		{
			const SOCKET kind = SocketOfKind(sockets[i].kind);
			// (Only sockets every node of the kind shows: one behind a setting may be hidden on a new node.)
			if (sockets[i].show && sockets[i].show[0])
				continue;
			if (pass == 0 ? kind == socket : side == ROWSIDE::INPUT ? AreSocketsCompatible(socket, kind) : AreSocketsCompatible(kind, socket))
				return &sockets[i];
		}
	}
	return nullptr;
}

maxon::Result<void> MaterialGraph::GetAddable(const SOCKET* match, ROWSIDE side, maxon::BaseArray<AddableNode>& nodes) const
{
	iferr_scope;
	for (const CyclesNode& node : GetCyclesNodes())
	{
		if (match && !FindFitting(node, *match, side))
			continue;
		AddableNode entry;
		entry.id = maxon::String(node.asset);
		entry.label = maxon::String(node.label);
		entry.tag = TagOf(node.tag);
		// By name, as the entries of a menu.
		maxon::Int at = nodes.GetCount();
		while (at > 0 && nodes[at - 1].label.Compare(entry.label) == maxon::COMPARERESULT::GREATER)
			--at;
		nodes.Insert(at, std::move(entry)) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> MaterialGraph::AddNode(const PanelGraph& graph, const maxon::String& id, maxon::Float x, maxon::Float y, const RowRef& wireFrom, const maxon::BaseArray<PanelWire>& remove)
{
	return Change([&](const maxon::nodes::NodesGraphModelRef& model) -> maxon::Result<void>
		{
			iferr_scope;
			const maxon::Id asset = MakeId(id) iferr_return;
			const CyclesNode* const definition = FindCyclesNode(asset);
			const maxon::GraphNode node = model.AddChild(maxon::Id(), asset) iferr_return;
			SetNodePlace(node, x / PLACE_SCALE, y / PLACE_SCALE);
			for (maxon::Int i = 0; i < graph.nodes.GetCount(); ++i)
			{
				// (As in MoveNodes: what was arranged here stays where it is.)
				if (_placed[i])
					continue;
				const maxon::GraphNode other = FindNode(model, i) iferr_return;
				SetNodePlace(other, graph.nodes[i].x / PLACE_SCALE, graph.nodes[i].y / PLACE_SCALE);
			}
			if (!wireFrom.IsValid() || !definition)
				return maxon::OK;
			for (const PanelWire& wire : remove)
			{
				const maxon::GraphNode to = FindPort(model, graph, wire.to) iferr_return;
				to.RemoveConnections(maxon::PORT_DIR::INPUT) iferr_return;
			}
			const PanelRow& row = graph.GetRow(wireFrom);
			const maxon::Bool forward = row.side == ROWSIDE::OUTPUT;
			const CyclesSocket* const socket = FindFitting(*definition, row.socket, forward ? ROWSIDE::INPUT : ROWSIDE::OUTPUT);
			if (!socket)
				return maxon::OK;
			const maxon::GraphNode end = FindPort(model, graph, wireFrom) iferr_return;
			const maxon::GraphNode list = (forward ? node.GetInputs() : node.GetOutputs()) iferr_return;
			const maxon::Id portId = MakeId(maxon::String(socket->port)) iferr_return;
			const maxon::GraphNode port = list.FindChild(portId) iferr_return;
			if (!port.IsValid())
				return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, FormatString("the new node has no port @", maxon::String(socket->port)));
			if (forward)
			{
				end.Connect(port) iferr_return;
			}
			else
			{
				end.RemoveConnections(maxon::PORT_DIR::INPUT) iferr_return;
				port.Connect(end) iferr_return;
			}
			return maxon::OK;
		});
}

} // namespace cyclesrender
