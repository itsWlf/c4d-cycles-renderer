// SPDX-License-Identifier: Apache-2.0
// The graph of a Cycles material for the node graph panel (material_graph.h). Reading order: a node's rows, the places, the
// wires, then the edits.

#include "c4d.h"
#include "maxon/datadescription_nodes.h"
#include "maxon/derived_nodeattributes.h"
#include "maxon/graph.h"
#include "maxon/graph_helper.h"
#include "maxon/nimbusbase.h"
#include "maxon/node_undo.h"
#include "maxon/url.h"

#include "../ipr/ipr_follow.h"
#include "../nodespace/cycles_nodes.h"
#include "../nodespace/node_place.h"
#include "../nodespace/object_link.h"
#include "../nodespace/osl_script.h"
#include "../nodespace/picture_sequence.h"
#include "../sdk_compat.h"
#include "graph_layout.h"
#include "material_graph.h"
#include "node_descriptions.h"

namespace cyclesrender
{

// The Node Editor's units to the panel's: its nodes are 128 wide and 158 apart at least, the panel's 200 wide.
static const maxon::Float PLACE_SCALE = 1.6;
// And the panel's width of a node to the editor's: the two of a new node.
static const maxon::Float WIDTH_SCALE = NODE_WIDTH / NODE_PLACE_WIDTH;

// The attribute on a node that keeps its size and sections: "<size>|<section>,<section>", the sections that are not as on a new
// node. An attribute of a node goes where the node goes: into a copy, a folder, a saved scene (measured).
static const maxon::Char* const DISPLAY_ATTRIBUTE = "com.wolfnimations.cyclesrender.panel.display";
// The attribute on a folder that keeps the places of its inputs and outputs as the panel draws them inside it, in its units: "<x> <y>|<x> <y>".
// (Cinema 4D's Node Editor keeps something of its own, which is not known well enough to share: docs/reference/c4d-sdk.md.)
static const maxon::Char* const BORDERS_ATTRIBUTE = "com.wolfnimations.cyclesrender.panel.borders";
static const maxon::Char* const ACTIVE_OUTPUT_PORT = "prop.is_active_output";
static const maxon::Char* const TEXTURE_COORDINATE = "com.wolfnimations.cyclesrender.node.texcoord";
static const maxon::Char* const NORMAL_MAP = "com.wolfnimations.cyclesrender.node.normalmap";
static const maxon::Char* const DISPLACEMENT = "com.wolfnimations.cyclesrender.node.displacement";
static const maxon::Char* const OBJECT_PORT = "prop.object";
static const maxon::Char* const IMAGE_PORT = "prop.image_file";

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
	if (_folders.IsEmpty())
		return model;
	return model.GetManager().CreateView(maxon::nodes::NodeSystemManagerInterface::FILTER::NONE, _folders[_folders.GetCount() - 1]);
}

maxon::String MaterialGraph::GetSolo() const
{
	const cinema::BaseMaterial* const material = GetMaterial();
	maxon::NodePath path;
	if (!HasCyclesGraph(material))
		return maxon::String();
	iferr (static_cast<const cinema::NodeMaterial*>(material)->GetSoloNodePath(maxon::Id(CYCLES_NODESPACE_ID), path))
		return maxon::String();
	return path.IsEmpty() ? maxon::String() : path.ToString();
}

maxon::Bool MaterialGraph::HasChanged() const
{
	iferr (const maxon::nodes::NodesGraphModelRef model = GetModel())
		return false;
	return _entered || model.GetModificationStamp() != _stamp || GetSolo() != _solo;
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
		case 'p':		// (a file, which only a script has)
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
			if (row.whole)
			{
				const maxon::Int number = port.GetEffectivePortValue<maxon::Int>().GetValueOr(maxon::Int(row.number)) iferr_return;
				row.text = maxon::String::IntToString(number);
				break;
			}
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
		case CONTROL::BUTTON:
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

// The widest range of a script's number that is a slider, as in the Attribute Manager (nodespace/osl_script_node.cpp).
static const maxon::Float64 SCRIPT_SLIDER_SPAN = 100.0;

// What a script says of an input beyond its kind: the control of a table's input may be none where a script's has a value.
static void DescribeScriptInput(const CyclesSocket& socket, const OslInputHints& hints, PanelRow& row)
{
	if (hints.computed)
	{
		// The script works it out while nothing is wired in.
		row.control = CONTROL::NONE;
		return;
	}
	if (socket.kind == 'v')
		row.control = CONTROL::VECTOR;
	row.shownOnly = socket.kind == 'p';
	if (socket.kind == 't' || row.shownOnly)
		row.control = CONTROL::TEXT;
	if (row.control != CONTROL::NUMBER)
		return;
	maxon::String options;
	for (const OslInputHints::Option& option : hints.options)
	{
		// (The two signs that part the options.)
		if (!row.whole || option.name.Find(";"_s, nullptr) || option.name.Find("|"_s, nullptr))
		{
			options = maxon::String();
			break;
		}
		options += (options.IsEmpty() ? maxon::String() : ";"_s) + maxon::String::IntToString(option.value) + "|"_s + option.name;
	}
	if (options.IsPopulated())
	{
		row.control = CONTROL::OPTION;
		row.options = options;
		row.text = maxon::String::IntToString(maxon::Int(row.number));
		return;
	}
	const maxon::Float64 span = hints.maximum - hints.minimum;
	row.slider = hints.hasRange && span <= SCRIPT_SLIDER_SPAN;
	row.low = hints.minimum;
	row.high = hints.maximum;
	row.step = row.whole ? 1.0 : row.slider && span <= 2.0 ? 0.01 : 0.1;
}

// What a script's code shows as: its first line with something in it that is no comment.
static maxon::String CodeLine(const maxon::String& code)
{
	maxon::BaseArray<maxon::String> lines;
	iferr (code.Split("\n"_s, true, lines))
		return maxon::String();
	for (maxon::String& line : lines)
	{
		line.Trim() iferr_ignore("Out of memory: with its spaces.");
		if (line.IsPopulated() && !line.StartsWith("//"_s) && !line.StartsWith("#"_s))
			return line;
	}
	return maxon::String();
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
			section.standard = group.open && group.id != "group.material"_s;
			section.open = section.standard;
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
	const OslInterface* const script = GetOslInterfaceOf(node) iferr_return;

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
			entry.picture = row.id == maxon::String(IMAGE_PORT);
			row.control = CONTROL::TEXT;
			row.shownOnly = true;
			if (port.IsValid())
			{
				const maxon::Url file = port.GetEffectivePortValue<maxon::Url>().GetValueOr(maxon::Url()) iferr_return;
				row.text = file.IsPopulated() ? file.GetName() : maxon::String();
			}
		}
		if (property.kind == 'o')
		{
			row.control = CONTROL::TEXT;
			row.shownOnly = true;
			if (port.IsValid())
			{
				const maxon::Uuid link = port.GetEffectivePortValue<maxon::Uuid>().GetValueOr(maxon::Uuid()) iferr_return;
				const cinema::BaseObject* const linked = FindLinkedObject(GetMaterial(), link) iferr_return;
				row.text = linked ? linked->GetName() : maxon::String();
			}
		}
		if (script && row.id == maxon::String(OSL_PORT_CODE))
		{
			// Several lines: they are written in the Attribute Manager.
			row.shownOnly = true;
			row.text = CodeLine(row.text);
		}
		const maxon::Bool last = row.id == "prop.image_sequence_refresh"_s;
		values.Insert(row.id, row.control == CONTROL::SWITCH ? (row.number != 0.0 ? "1"_s : "0"_s) : row.text) iferr_return;
		settings.Append(std::move(row)) iferr_return;
		const maxon::String* const source = last ? values.FindValue("prop.image_source"_s) : nullptr;
		if (source && (*source == "SEQUENCE"_s || *source == "MOVIE"_s))
		{
			PanelRow detect;
			detect.id = maxon::String(CYCLES_COMMAND_DETECT_FRAMES);
			detect.label = "Detect Frames"_s;
			detect.control = CONTROL::BUTTON;
			settings.Append(std::move(detect)) iferr_return;
		}
	}
	if (script)
	{
		PanelRow button;
		button.id = maxon::String(CYCLES_COMMAND_OSL_READ);
		button.label = "Read Script"_s;
		button.control = CONTROL::BUTTON;
		settings.Append(std::move(button)) iferr_return;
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
				if (script)
				{
					DescribeScriptInput(sockets[i], script->hints[i], row);
					// (An input whose type the script has changed may still hold a value of the old type, which is not read: its default shows.)
					if (row.shownOnly && port.IsValid())
					{
						iferr (const maxon::Url file = port.GetEffectivePortValue<maxon::Url>().GetValueOr(maxon::Url()))
							row.text = maxon::String();
						else
							row.text = file.IsPopulated() ? file.GetName() : maxon::String();
					}
					else if (ReadValue(port, row) == maxon::FAILED)
					{
						row.number = sockets[i].value[0];
					}
				}
				else
				{
					ReadValue(port, row) iferr_return;
				}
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

// The wire at @p port: what comes into it (@p dir INPUT), or the first thing it goes to.
static maxon::Result<maxon::GraphNode> OtherEnd(const maxon::GraphNode& port, maxon::PORT_DIR dir)
{
	iferr_scope;
	maxon::GraphNode other;
	port.GetConnections(dir, [&other](const maxon::GraphConnection& connection) -> maxon::Result<maxon::Bool>
		{
			other = connection.first;
			return false;
		}) iferr_return;
	return other;
}

// The kind of a port of a folder or a Wire Rerouter: that of the Cycles socket its wires lead to in the end.
static maxon::Result<SOCKET> FindKind(maxon::GraphNode port)
{
	iferr_scope;
	const maxon::GraphNode start = port;
	for (const maxon::PORT_DIR dir : { maxon::PORT_DIR::INPUT, maxon::PORT_DIR::OUTPUT })
	{
		port = start;
		for (maxon::Int guard = 0; guard < 64; ++guard)
		{
			port = OtherEnd(port, dir) iferr_return;
			if (!port.IsValid())
				break;
			const maxon::GraphNode owner = port.GetAncestor(maxon::NODE_KIND::NODE) iferr_return;
			const CyclesNode* const definition = FindCyclesNodeOf(owner) iferr_return;
			if (!definition)
				continue;
			const maxon::String id = port.GetId().ToString();
			const CyclesSocket* const sockets = dir == maxon::PORT_DIR::INPUT ? definition->outputs : definition->inputs;
			const maxon::Int count = dir == maxon::PORT_DIR::INPUT ? definition->outputCount : definition->inputCount;
			for (maxon::Int i = 0; i < count; ++i)
			{
				if (id == maxon::String(sockets[i].port))
					return SocketOfKind(sockets[i].kind);
			}
			break;
		}
	}
	return SOCKET::OTHER;
}

// The ports a node has, as rows on @p side: of a folder, a Wire Rerouter, a node of another space.
// With @p values the inputs show the value they hold while nothing is wired in.
maxon::Result<void> MaterialGraph::ReadPorts(const maxon::GraphNode& list, ROWSIDE side, PanelNode& entry, maxon::Bool values) const
{
	iferr_scope;
	// In the order their attribute says, as the Node Editor has them; the list itself goes by the ids.
	const maxon::Int first = entry.rows.GetCount();
	maxon::BaseArray<maxon::Int> orders;
	list.GetChildren([&](const maxon::GraphNode& port) -> maxon::Result<maxon::Bool>
		{
			iferr_scope;
			PanelRow row;
			row.id = port.GetId().ToString();
			row.label = OptOrDefault(port.GetValue<decltype(maxon::EffectiveName)>()) iferr_return;
			if (row.label.IsEmpty())
				row.label = row.id;
			row.side = side;
			row.socket = FindKind(port) iferr_return;
			if (values)
			{
				row.whole = row.socket == SOCKET::INTEGER;
				row.control = row.socket == SOCKET::NUMBER || row.whole ? CONTROL::NUMBER : row.socket == SOCKET::SWITCH ? CONTROL::SWITCH : row.socket == SOCKET::COLOR ? CONTROL::COLOR :
					row.socket == SOCKET::VECTOR && !IsImpliedVector(row.label) ? CONTROL::VECTOR : CONTROL::NONE;
				// (Its own value may be of another type than what it is wired to.)
				iferr (ReadValue(port, row))
					row.control = CONTROL::NONE;
			}
			const maxon::Int order = OptOrDefault(port.GetValue<decltype(maxon::nodes::ReqOrderIndex)>()) iferr_return;
			maxon::Int at = orders.GetCount();
			while (at > 0 && orders[at - 1] > order)
				--at;
			orders.Insert(at, order) iferr_return;
			entry.rows.Insert(first + at, std::move(row)) iferr_return;
			return true;
		}, maxon::NODE_KIND::PORT_MASK) iferr_return;
	return maxon::OK;
}

static maxon::Float ReadWidth(const maxon::String& text)
{
	iferr_scope_handler
	{
		return NODE_WIDTH;
	};
	const maxon::Int width = text.ToInt() iferr_return;
	return maxon::ClampValue(maxon::Float(width), NODE_NARROWEST, NODE_WIDEST);
}

// The size and the open sections (DISPLAY_ATTRIBUTE).
static maxon::Result<void> ReadDisplay(const maxon::GraphNode& node, PanelNode& entry)
{
	iferr_scope;
	maxon::InternedId attribute;
	attribute.Init(maxon::String(DISPLAY_ATTRIBUTE)) iferr_return;
	const maxon::Opt<const maxon::String&> stored = node.GetValue<maxon::String>(attribute) iferr_return;
	if (!stored)
		return maxon::OK;
	maxon::BaseArray<maxon::String> parts;
	stored->Split("|"_s, false, parts) iferr_return;
	if (parts.IsEmpty())
		return maxon::OK;
	entry.size = parts[0] == "1"_s ? NODESIZE::SMALL : parts[0] == "2"_s ? NODESIZE::WIRED : NODESIZE::FULL;
	maxon::BaseArray<maxon::String> toggled;
	// (Nothing behind the bar: Split() gives one part only.)
	if (parts.GetCount() > 1)
	{
		parts[1].Split(","_s, true, toggled) iferr_return;
	}
	for (PanelSection& section : entry.sections)
	{
		for (const maxon::String& id : toggled)
		{
			if (id == section.id)
				section.open = !section.standard;
		}
	}
	return maxon::OK;
}

maxon::Result<void> MaterialGraph::ReadNode(const maxon::GraphNode& node, PanelNode& entry) const
{
	iferr_scope;
	entry.key = node.GetPath().ToString();
	entry.title = OptOrDefault(node.GetValue<decltype(maxon::EffectiveName)>()) iferr_return;
	entry.solo = _solo.IsPopulated() && (_solo == entry.key || _solo.StartsWith(entry.key + "/"_s) || _solo.StartsWith(entry.key + ">"_s) || _solo.StartsWith(entry.key + "<"_s));
	const maxon::IdAndVersion asset = OptOrDefault(node.GetValue<decltype(maxon::nodes::AssetId)>()) iferr_return;
	const CyclesNode* const definition = FindCyclesNodeOf(node) iferr_return;
	if (definition)
	{
		if (entry.title.IsEmpty())
			entry.title = maxon::String(definition->label);
		ReadKnownNode(node, *definition, entry) iferr_return;
	}
	else
	{
		entry.tag = NODETAG::GROUP;
		// (Measured: a folder has no asset id. A folder without a node in it only passes its inputs on.)
		entry.folder = asset.Get<0>().IsEmpty();
		if (entry.title.IsEmpty())
			entry.title = "Folder"_s;
		const maxon::GraphNode outputs = node.GetOutputs() iferr_return;
		ReadPorts(outputs, ROWSIDE::OUTPUT, entry) iferr_return;
		const maxon::GraphNode inputs = node.GetInputs() iferr_return;
		ReadPorts(inputs, ROWSIDE::INPUT, entry, true) iferr_return;
	}
	return ReadDisplay(node, entry);
}

// ---- The graph -------------------------------------------------------------------------------------------------------

maxon::Result<void> MaterialGraph::ReadWires(const maxon::nodes::NodesGraphModelRef& model, PanelGraph& graph) const
{
	iferr_scope;
	const maxon::String folder = _folders.IsEmpty() ? maxon::String() : _folders[_folders.GetCount() - 1].ToString();
	maxon::HashMap<maxon::String, maxon::Int> indices;
	for (maxon::Int i = 0; i < graph.nodes.GetCount(); ++i)
	{
		// (A wire from the folder's own input comes from the node that stands for its inputs.)
		if (_borders[i] != BORDER::OUTPUTS)
		{
			indices.Insert(_borders[i] == BORDER::INPUTS ? folder : graph.nodes[i].key, i) iferr_return;
		}
	}
	for (maxon::Int i = 0; i < graph.nodes.GetCount(); ++i)
	{
		for (maxon::Int row = 0; row < graph.nodes[i].rows.GetCount(); ++row)
		{
			if (graph.nodes[i].rows[row].side != ROWSIDE::INPUT)
				continue;
			const maxon::GraphNode port = LookUpPort(model, graph, { i, row }) iferr_return;
			if (!port.IsValid())
				continue;
			const maxon::GraphNode source = OtherEnd(port, maxon::PORT_DIR::INPUT) iferr_return;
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

maxon::Result<void> MaterialGraph::FindFolders(maxon::BaseArray<maxon::String>& names)
{
	iferr_scope;
	const maxon::nodes::NodesGraphModelRef model = static_cast<const cinema::NodeMaterial*>(GetMaterial())->GetGraph(maxon::Id(CYCLES_NODESPACE_ID)) iferr_return;
	names.Reset();
	for (maxon::Int i = 0; i < _folders.GetCount(); ++i)
	{
		const maxon::GraphNode folder = model.GetNode(_folders[i]);
		if (!folder.IsValid())
		{
			_folders.Resize(i) iferr_return;
			break;
		}
		const maxon::String name = OptOrDefault(folder.GetValue<decltype(maxon::EffectiveName)>()) iferr_return;
		names.Append(name.IsPopulated() ? name : "Folder"_s) iferr_return;
	}
	return maxon::OK;
}

static maxon::Result<maxon::InternedId> BordersAttribute()
{
	iferr_scope;
	maxon::InternedId attribute;
	attribute.Init(maxon::String(BORDERS_ATTRIBUTE)) iferr_return;
	return attribute;
}

// The place of the inputs (@p index 0) or the outputs (1) of @p folder. False: none is stored.
static maxon::Result<maxon::Bool> ReadBorderPlace(const maxon::GraphNode& folder, maxon::Int index, PanelNode& entry)
{
	iferr_scope;
	const maxon::InternedId attribute = BordersAttribute() iferr_return;
	const maxon::Opt<const maxon::String&> stored = folder.GetValue<maxon::String>(attribute) iferr_return;
	if (!stored)
		return false;
	maxon::BaseArray<maxon::String> places;
	stored->Split("|"_s, false, places) iferr_return;
	if (index >= places.GetCount())
		return false;
	maxon::BaseArray<maxon::String> numbers;
	places[index].Split(" "_s, true, numbers) iferr_return;
	if (numbers.GetCount() < 2)
		return false;
	const maxon::Int left = numbers[0].ToInt() iferr_return;
	const maxon::Int top = numbers[1].ToInt() iferr_return;
	entry.x = maxon::Float(left);
	entry.y = maxon::Float(top);
	if (numbers.GetCount() > 2)
		entry.width = ReadWidth(numbers[2]);
	return true;
}

// The open folder's inputs and outputs as nodes, where they were put or else left and right of what is in it.
maxon::Result<void> MaterialGraph::ReadBorders(const maxon::nodes::NodesGraphModelRef& model, PanelGraph& graph)
{
	iferr_scope;
	const maxon::GraphNode folder = model.GetViewRoot();
	maxon::Float left = 0.0;
	maxon::Float right = 0.0;
	maxon::Float top = 0.0;
	for (maxon::Int i = 0; i < graph.nodes.GetCount(); ++i)
	{
		const PanelNode& node = graph.nodes[i];
		left = i ? maxon::Min(left, node.x) : node.x;
		right = i ? maxon::Max(right, node.x + node.width) : node.x + node.width;
		top = i ? maxon::Min(top, node.y) : node.y;
	}
	for (const BORDER border : { BORDER::INPUTS, BORDER::OUTPUTS })
	{
		PanelNode entry;
		entry.key = folder.GetPath().ToString() + (border == BORDER::INPUTS ? "<"_s : ">"_s);
		entry.title = border == BORDER::INPUTS ? "Folder Inputs"_s : "Folder Outputs"_s;
		entry.tag = NODETAG::GROUP;
		entry.border = true;
		entry.x = border == BORDER::INPUTS ? left - COLUMN_WIDTH : right + COLUMN_WIDTH - NODE_WIDTH;
		entry.y = top;
		const maxon::GraphNode list = (border == BORDER::INPUTS ? folder.GetInputs() : folder.GetOutputs()) iferr_return;
		// What comes into the folder goes out of its node in here.
		ReadPorts(list, border == BORDER::INPUTS ? ROWSIDE::OUTPUT : ROWSIDE::INPUT, entry) iferr_return;
		PanelRow more;
		more.id = "new"_s;
		more.label = border == BORDER::INPUTS ? "New Input"_s : "New Output"_s;
		more.side = border == BORDER::INPUTS ? ROWSIDE::OUTPUT : ROWSIDE::INPUT;
		more.socket = SOCKET::OTHER;
		more.fresh = true;
		entry.rows.Append(std::move(more)) iferr_return;
		iferr (const maxon::Bool placed = ReadBorderPlace(folder, border == BORDER::INPUTS ? 0 : 1, entry))
			return err;
		_paths.Append(folder.GetPath()) iferr_return;
		_placed.Append(placed) iferr_return;
		_borders.Append(border) iferr_return;
		graph.nodes.Append(std::move(entry)) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> MaterialGraph::Load(PanelGraph& graph)
{
	iferr_scope;
	graph = PanelGraph();
	_paths.Reset();
	_placed.Reset();
	_borders.Reset();
	_entered = false;
	if (!HasCyclesGraph(GetMaterial()))
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "the material is gone"_s);
	FindFolders(graph.folders) iferr_return;
	const maxon::nodes::NodesGraphModelRef model = GetModel() iferr_return;
	_stamp = model.GetModificationStamp();
	_solo = GetSolo();
	graph.name = GetMaterial()->GetName();
	maxon::Bool missing = false;
	model.GetViewRoot().GetChildren([&](const maxon::GraphNode& node) -> maxon::Result<maxon::Bool>
		{
			iferr_scope;
			PanelNode entry;
			ReadNode(node, entry) iferr_return;
			maxon::Float width = NODE_WIDTH / WIDTH_SCALE;
			const maxon::Bool placed = GetNodePlace(node, entry.x, entry.y, &width);
			entry.width = maxon::ClampValue(maxon::Floor(width * WIDTH_SCALE + 0.5), NODE_NARROWEST, NODE_WIDEST);
			entry.x *= PLACE_SCALE;
			entry.y *= PLACE_SCALE;
			missing = missing || !placed;
			_paths.Append(node.GetPath()) iferr_return;
			_placed.Append(placed) iferr_return;
			_borders.Append(BORDER::NONE) iferr_return;
			graph.nodes.Append(std::move(entry)) iferr_return;
			return true;
		}, maxon::NODE_KIND::NODE) iferr_return;
	if (missing)
	{
		// (Arranged by the wires among them, before the folder's own ends are put beside them.)
		ReadWires(model, graph) iferr_return;
		Arrange(graph, _placed) iferr_return;
		graph.wires.Reset();
	}
	if (_folders.IsPopulated())
	{
		ReadBorders(model, graph) iferr_return;
	}
	return ReadWires(model, graph);
}

maxon::Result<maxon::GraphNode> MaterialGraph::FindNode(const maxon::nodes::NodesGraphModelRef& model, maxon::Int node) const
{
	const maxon::GraphNode found = model.GetNode(_paths[node]);
	if (!found.IsValid())
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "the node is gone"_s);
	return found;
}

maxon::Result<maxon::GraphNode> MaterialGraph::LookUpPort(const maxon::nodes::NodesGraphModelRef& model, const PanelGraph& graph, const RowRef& ref) const
{
	iferr_scope;
	const PanelRow& row = graph.GetRow(ref);
	if (row.fresh)
		return maxon::GraphNode();
	const maxon::GraphNode node = FindNode(model, ref.node) iferr_return;
	const maxon::Bool outputs = _borders[ref.node] == BORDER::NONE ? row.side == ROWSIDE::OUTPUT : _borders[ref.node] == BORDER::OUTPUTS;
	const maxon::GraphNode list = (outputs ? node.GetOutputs() : node.GetInputs()) iferr_return;
	const maxon::Id id = MakeId(row.id) iferr_return;
	return list.FindChild(id);
}

maxon::Result<maxon::GraphNode> MaterialGraph::FindPort(const maxon::nodes::NodesGraphModelRef& model, const PanelGraph& graph, const RowRef& ref) const
{
	iferr_scope;
	const maxon::GraphNode port = LookUpPort(model, graph, ref) iferr_return;
	if (!port.IsValid())
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, FormatString("the node has no port @", graph.GetRow(ref).id));
	return port;
}

void MaterialGraph::Enter(const PanelGraph& graph, maxon::Int node)
{
	_folders.Append(_paths[node]) iferr_ignore("Out of memory: the folder stays closed.");
	_entered = true;
}

void MaterialGraph::Leave(maxon::Int depth)
{
	if (depth >= _folders.GetCount())
		return;
	_folders.Resize(depth) iferr_ignore("An array is only made shorter.");
	_entered = true;
}

// ---- The active output -----------------------------------------------------------------------------------------------

static maxon::Result<maxon::Id> AssetOf(const maxon::GraphNode& node)
{
	iferr_scope;
	const maxon::IdAndVersion asset = OptOrDefault(node.GetValue<decltype(maxon::nodes::AssetId)>()) iferr_return;
	return asset.Get<0>();
}

// Of several outputs of a kind one is the active one, as in Blender: the others of the kind of @p output are switched off.
static maxon::Result<void> ClearOtherOutputs(const maxon::nodes::NodesGraphModelRef& model, const maxon::GraphNode& output)
{
	iferr_scope;
	const maxon::Id asset = AssetOf(output) iferr_return;
	maxon::BaseArray<maxon::GraphNode> others;
	model.GetViewRoot().GetInnerNodes(maxon::NODE_KIND::NODE, false, [&](const maxon::GraphNode& node) -> maxon::Result<maxon::Bool>
		{
			iferr_scope;
			const maxon::Id own = AssetOf(node) iferr_return;
			if (own == asset && node.GetPath() != output.GetPath())
			{
				others.Append(node) iferr_return;
			}
			return true;
		}) iferr_return;
	for (const maxon::GraphNode& node : others)
	{
		SetCyclesActiveOutput(node, false) iferr_return;
	}
	return maxon::OK;
}

// ---- The edits -------------------------------------------------------------------------------------------------------

template <typename EDIT> maxon::Result<void> MaterialGraph::Change(EDIT&& edit, maxon::Bool undo)
{
	iferr_scope;
	// Before the document is changed from a window: a view that is being drawn reads it in another thread ("Be sure to call this routine always
	// when a document is modified asynchronously", c4d_general.h).
	cinema::StopAllThreads();
	const maxon::nodes::NodesGraphModelRef model = GetModel() iferr_return;
	cinema::BaseMaterial* const material = GetMaterial();
	cinema::BaseDocument* const doc = material->GetDocument();
	// The document's own step around the whole edit; the graph makes none of its own.
	maxon::DataDictionary userData;
	userData.Set(maxon::nodes::UndoMode, maxon::nodes::UNDO_MODE::NONE) iferr_return;
	if (undo)
	{
		doc->StartUndo();
		doc->AddUndo(cinema::UNDOTYPE::CHANGE, material);
	}
	finally
	{
		if (undo)
			doc->EndUndo();
		cinema::EventAdd();
	};
	maxon::GraphTransaction transaction = model.BeginTransaction(userData) iferr_return;
	edit(model) iferr_return;
	transaction.Commit(userData) iferr_return;
	return maxon::OK;
}

maxon::Result<void> MaterialGraph::StorePlaces(const maxon::nodes::NodesGraphModelRef& model, const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes, maxon::Bool widths) const
{
	iferr_scope;
	maxon::Bool borders = false;
	for (maxon::Int i = 0; i < graph.nodes.GetCount(); ++i)
	{
		maxon::Bool stored = !_placed[i];
		for (const maxon::Int moved : nodes)
			stored = stored || moved == i;
		borders = borders || (stored && _borders[i] != BORDER::NONE);
		if (!stored || _borders[i] != BORDER::NONE)
			continue;
		// (One that was deleted in the same step.)
		const maxon::GraphNode node = model.GetNode(_paths[i]);
		if (node.IsValid() && !SetNodePlace(node, graph.nodes[i].x / PLACE_SCALE, graph.nodes[i].y / PLACE_SCALE, widths ? graph.nodes[i].width / WIDTH_SCALE : 0.0))
			return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "the node's place could not be stored"_s);
	}
	if (!borders)
		return maxon::OK;
	// Both together: they lie beside each other in the graph, inputs first.
	maxon::String places;
	for (maxon::Int i = 0; i < graph.nodes.GetCount(); ++i)
	{
		if (_borders[i] == BORDER::NONE)
			continue;
		places += (places.IsEmpty() ? maxon::String() : "|"_s) + maxon::String::IntToString(maxon::Int(maxon::Floor(graph.nodes[i].x + 0.5))) + " "_s +
			maxon::String::IntToString(maxon::Int(maxon::Floor(graph.nodes[i].y + 0.5)));
		if (graph.nodes[i].width != NODE_WIDTH)
			places += " "_s + maxon::String::IntToString(maxon::Int(graph.nodes[i].width));
	}
	const maxon::InternedId attribute = BordersAttribute() iferr_return;
	model.GetViewRoot().SetValue(attribute, maxon::MoveDataPtr(std::move(places))) iferr_return;
	return maxon::OK;
}

maxon::Result<void> MaterialGraph::CollectNodes(const maxon::nodes::NodesGraphModelRef& model, const maxon::BaseArray<maxon::Int>& nodes, maxon::BaseArray<maxon::GraphNode>& found) const
{
	iferr_scope;
	for (const maxon::Int index : nodes)
	{
		if (_borders[index] != BORDER::NONE)
			continue;
		const maxon::GraphNode node = FindNode(model, index) iferr_return;
		found.Append(node) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<maxon::GraphNode> MaterialGraph::AddFolderPort(const maxon::nodes::NodesGraphModelRef& model, const PanelRow& row, BORDER border) const
{
	iferr_scope;
	const maxon::GraphNode folder = model.GetViewRoot();
	const maxon::GraphNode list = (border == BORDER::INPUTS ? folder.GetInputs() : folder.GetOutputs()) iferr_return;
	// Behind the ones that are there: the order they show in is an attribute.
	maxon::Int order = 0;
	list.GetChildren([&order](const maxon::GraphNode& port) -> maxon::Result<maxon::Bool>
		{
			iferr_scope;
			const maxon::Int index = OptOrDefault(port.GetValue<decltype(maxon::nodes::ReqOrderIndex)>()) iferr_return;
			order = maxon::Max(order, index);
			return true;
		}, maxon::NODE_KIND::PORT_MASK) iferr_return;
	maxon::Uuid unique;
	unique.CreateId() iferr_return;
	maxon::String name = unique.ToString();
	name.Replace("{"_s, ""_s) iferr_return;
	name.Replace("}"_s, ""_s) iferr_return;
	const maxon::Id id = MakeId("port."_s + name.ToLower()) iferr_return;
	const maxon::GraphNode port = list.AddPort(id) iferr_return;
	port.SetValue(maxon::NODE::BASE::NAME, row.label) iferr_return;
	port.SetValue(maxon::nodes::ReqOrderIndex, order + 1) iferr_return;
	maxon::DataType type;
	switch (row.socket)
	{
		case SOCKET::NUMBER: type = maxon::GetDataType<maxon::Float>(); break;
		case SOCKET::INTEGER: type = maxon::GetDataType<maxon::Int>(); break;
		case SOCKET::SWITCH: type = maxon::GetDataType<maxon::Bool>(); break;
		case SOCKET::VECTOR: type = maxon::GetDataType<maxon::Vector>(); break;
		case SOCKET::TEXT: type = maxon::GetDataType<maxon::String>(); break;
		case SOCKET::SHADER:
		case SOCKET::COLOR: type = maxon::GetDataType<maxon::Color>(); break;
		default: break;
	}
	if (type)
	{
		port.SetValue(maxon::nodes::FixedPortType, type) iferr_return;
	}
	if (border != BORDER::INPUTS)
		return port;
	// The value the input had, so that nothing changes until something is wired in or it is changed outside.
	switch (row.control)
	{
		case CONTROL::NUMBER:
			if (row.whole)
			{
				port.SetPortValue(maxon::Int(row.number)) iferr_return;
			}
			else
			{
				port.SetPortValue(row.number) iferr_return;
			}
			break;
		case CONTROL::SWITCH: port.SetPortValue(maxon::Bool(row.number != 0.0)) iferr_return; break;
		case CONTROL::COLOR: port.SetPortValue(maxon::Color(row.vector.x, row.vector.y, row.vector.z)) iferr_return; break;
		case CONTROL::VECTOR: port.SetPortValue(row.vector) iferr_return; break;
		case CONTROL::OPTION:
			if (row.whole)
			{
				const maxon::Int number = row.text.ToInt() iferr_return;
				port.SetPortValue(number) iferr_return;
			}
			break;
		case CONTROL::TEXT:
			if (!row.shownOnly)
			{
				port.SetPortValue(row.text) iferr_return;
			}
			break;
		default: break;
	}
	return port;
}

maxon::Result<void> MaterialGraph::Apply(const PanelGraph& graph, const GraphEdit& edit)
{
	return Change([&](const maxon::nodes::NodesGraphModelRef& model) -> maxon::Result<void>
		{
			iferr_scope;
			for (const PanelWire& wire : edit.remove)
			{
				const maxon::GraphNode to = FindPort(model, graph, wire.to) iferr_return;
				to.RemoveConnections(maxon::PORT_DIR::INPUT) iferr_return;
			}
			maxon::BaseArray<maxon::GraphNode> erased;
			CollectNodes(model, edit.erase, erased) iferr_return;
			for (const maxon::GraphNode& node : erased)
			{
				node.Remove() iferr_return;
			}
			for (const PanelWire& wire : edit.add)
			{
				const maxon::GraphNode from = (graph.GetRow(wire.from).fresh ? AddFolderPort(model, graph.GetRow(wire.to), BORDER::INPUTS) : FindPort(model, graph, wire.from)) iferr_return;
				const maxon::GraphNode to = (graph.GetRow(wire.to).fresh ? AddFolderPort(model, graph.GetRow(wire.from), BORDER::OUTPUTS) : FindPort(model, graph, wire.to)) iferr_return;
				// An input takes one wire: the new one replaces the old.
				to.RemoveConnections(maxon::PORT_DIR::INPUT) iferr_return;
				from.Connect(to) iferr_return;
			}
			if (edit.move.IsPopulated())
			{
				StorePlaces(model, graph, edit.move) iferr_return;
			}
			return maxon::OK;
		});
}

// The name of the file of an image node, empty without one.
static maxon::Result<maxon::String> GetImageFileName(const maxon::GraphNode& node)
{
	iferr_scope;
	const maxon::GraphNode inputs = node.GetInputs() iferr_return;
	const maxon::GraphNode port = inputs.FindChild(maxon::Id(IMAGE_PORT)) iferr_return;
	if (!port.IsValid())
		return maxon::String();
	const maxon::Url file = port.GetEffectivePortValue<maxon::Url>().GetValueOr(maxon::Url()) iferr_return;
	return file.IsPopulated() ? file.GetName() : maxon::String();
}

maxon::Result<void> MaterialGraph::SetValue(const PanelGraph& graph, const RowRef& ref, VALUESTEP step)
{
	iferr_scope;
	Change([&](const maxon::nodes::NodesGraphModelRef& model) -> maxon::Result<void>
		{
			iferr_scope;
			const PanelRow& row = graph.GetRow(ref);
			const maxon::GraphNode port = FindPort(model, graph, ref) iferr_return;
			switch (row.shownOnly ? CONTROL::NONE : row.control)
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
					if (row.id == maxon::String(ACTIVE_OUTPUT_PORT) && row.number != 0.0)
					{
						const maxon::GraphNode output = FindNode(model, ref.node) iferr_return;
						ClearOtherOutputs(model, output) iferr_return;
					}
					break;
				case CONTROL::OPTION:
				{
					if (row.whole)
					{
						const maxon::Int number = row.text.ToInt() iferr_return;
						port.SetPortValue(number) iferr_return;
						break;
					}
					const maxon::Id option = MakeId(row.text) iferr_return;
					port.SetPortValue(option) iferr_return;
					if (row.id == "prop.image_source"_s)
					{
						const maxon::GraphNode image = FindNode(model, ref.node) iferr_return;
						ImageSequence sequence = GetImageSequence(image) iferr_return;
						// (Until the transaction ends the graph still gives the source from before.)
						sequence.source = row.text == "MOVIE"_s ? IMAGESOURCE::MOVIE : IMAGESOURCE::FILE;
						const maxon::String file = GetImageFileName(image) iferr_return;
						if (FollowMovie(file, false, GetMaterial()->GetDocument(), sequence))
						{
							SetImageSequence(image, sequence) iferr_return;
						}
					}
					break;
				}
				case CONTROL::COLOR:
					port.SetPortValue(maxon::Color(row.vector.x, row.vector.y, row.vector.z)) iferr_return;
					break;
				case CONTROL::VECTOR:
					port.SetPortValue(row.vector) iferr_return;
					break;
				case CONTROL::TEXT:
					port.SetPortValue(row.text) iferr_return;
					break;
				default:
					return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, "this value cannot be changed here"_s);
			}
			return maxon::OK;
		}, step != VALUESTEP::NEXT) iferr_return;
	// During a drag no message and no timer reaches the IPR: it is told.
	if (step != VALUESTEP::WHOLE)
		FollowIprEdit();
	return maxon::OK;
}

maxon::Result<void> MaterialGraph::CancelValue()
{
	cinema::StopAllThreads();
	cinema::BaseMaterial* const material = GetMaterial();
	cinema::BaseDocument* const doc = material ? material->GetDocument() : nullptr;
	// The drag's own step is the last one: nothing else ran in between.
	if (!doc || !doc->DoUndo())
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "the value could not be put back"_s);
	cinema::EventAdd();
	return maxon::OK;
}

maxon::Result<void> MaterialGraph::PressButton(const PanelGraph& graph, const RowRef& ref)
{
	iferr_scope;
	const maxon::Bool frames = graph.GetRow(ref).id == maxon::String(CYCLES_COMMAND_DETECT_FRAMES);
	if (!frames && graph.GetRow(ref).id != maxon::String(CYCLES_COMMAND_OSL_READ))
		return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, "this button does nothing here"_s);
	const maxon::nodes::NodesGraphModelRef model = GetModel() iferr_return;
	const maxon::GraphNode node = FindNode(model, ref.node) iferr_return;
	cinema::StopAllThreads();
	// (The graph makes the undo step itself, as with the Node Editor's button; a button that can do nothing makes none.)
	const maxon::String done = (frames ? DetectImageFrames(model, node, GetMaterial()->GetDocument()) : ReadOslScript(model, node, GetMaterial()->GetDocument())) iferr_return;
	const maxon::String said = (frames ? "Cycles Render: Detect Frames: "_s : "Cycles Render: the OSL script "_s) + done;
	ApplicationOutput("@", said);
	cinema::StatusSetText(said);
	cinema::EventAdd();
	return maxon::OK;
}

maxon::Result<void> MaterialGraph::StoreDisplay(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes)
{
	return Change([&](const maxon::nodes::NodesGraphModelRef& model) -> maxon::Result<void>
		{
			iferr_scope;
			maxon::InternedId attribute;
			attribute.Init(maxon::String(DISPLAY_ATTRIBUTE)) iferr_return;
			for (const maxon::Int index : nodes)
			{
				if (_borders[index] != BORDER::NONE)
					continue;
				const PanelNode& entry = graph.nodes[index];
				maxon::String text = maxon::String::IntToString(maxon::Int(entry.size)) + "|"_s;
				maxon::Bool first = true;
				for (const PanelSection& section : entry.sections)
				{
					if (section.open == section.standard)
						continue;
					text += (first ? maxon::String() : ","_s) + section.id;
					first = false;
				}
				const maxon::GraphNode node = FindNode(model, index) iferr_return;
				node.SetValue(attribute, maxon::MoveDataPtr(std::move(text))) iferr_return;
			}
			return maxon::OK;
		});
}

maxon::Result<void> MaterialGraph::StoreWidth(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes)
{
	return Change([&](const maxon::nodes::NodesGraphModelRef& model) -> maxon::Result<void>
		{
			return StorePlaces(model, graph, nodes, true);
		});
}

maxon::Result<void> MaterialGraph::SetSolo(const PanelGraph& graph, maxon::Int node)
{
	iferr_scope;
	cinema::StopAllThreads();
	cinema::BaseMaterial* const material = GetMaterial();
	if (!HasCyclesGraph(material))
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "the material is gone"_s);
	const maxon::NimbusBaseRef nimbus = material->GetNimbusRef(maxon::Id(CYCLES_NODESPACE_ID));
	if (!nimbus)
		return maxon::IllegalStateError(MAXON_SOURCE_LOCATION, "the material has no graph"_s);
	cinema::BaseDocument* const doc = material->GetDocument();
	doc->StartUndo();
	doc->AddUndo(cinema::UNDOTYPE::CHANGE, material);
	finally
	{
		doc->EndUndo();
		cinema::EventAdd();
	};
	nimbus.SetPath(maxon::NIMBUS_PATH::SOLO, node == NOTOK ? maxon::NodePath() : _paths[node]) iferr_return;
	// (The path is no part of the graph: without this nothing that watches the material would look at it.)
	material->SetDirty(cinema::DIRTYFLAGS::DATA);
	return maxon::OK;
}

maxon::Result<void> MaterialGraph::Duplicate(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes, maxon::Float dx, maxon::Float dy, NodeKeys& made)
{
	return Change([&](const maxon::nodes::NodesGraphModelRef& model) -> maxon::Result<void>
		{
			iferr_scope;
			StorePlaces(model, graph, maxon::BaseArray<maxon::Int>()) iferr_return;
			maxon::BaseArray<maxon::GraphNode> originals;
			CollectNodes(model, nodes, originals) iferr_return;
			const auto copies = model.Duplicate(originals, true) iferr_return;
			const maxon::GraphNode root = model.GetViewRoot();
			for (const maxon::Int index : nodes)
			{
				const maxon::InternedId* const id = _paths[index].IsEmpty() ? nullptr : copies.first.FindValue(_paths[index].GetLastId());
				if (!id || _borders[index] != BORDER::NONE)
					continue;
				const maxon::GraphNode copy = root.FindChild(*id) iferr_return;
				if (!copy.IsValid())
					continue;
				SetNodePlace(copy, (graph.nodes[index].x + dx) / PLACE_SCALE, (graph.nodes[index].y + dy) / PLACE_SCALE);
				made.Append(copy.GetPath().ToString()) iferr_return;
			}
			return maxon::OK;
		});
}

maxon::Result<void> MaterialGraph::MakeFolder(const PanelGraph& graph, const maxon::BaseArray<maxon::Int>& nodes, NodeKeys& made)
{
	return Change([&](const maxon::nodes::NodesGraphModelRef& model) -> maxon::Result<void>
		{
			iferr_scope;
			StorePlaces(model, graph, maxon::BaseArray<maxon::Int>()) iferr_return;
			maxon::BaseArray<maxon::GraphNode> grouped;
			CollectNodes(model, nodes, grouped) iferr_return;
			if (grouped.IsEmpty())
				return maxon::IllegalArgumentError(MAXON_SOURCE_LOCATION, "no node to put into a folder"_s);
			// The folder in the middle of what it takes in.
			maxon::Float x = 0.0;
			maxon::Float y = 0.0;
			for (const maxon::Int index : nodes)
			{
				x += graph.nodes[index].x / maxon::Float(nodes.GetCount());
				y += graph.nodes[index].y / maxon::Float(nodes.GetCount());
			}
			const maxon::GraphNode folder = model.MoveToGroup(maxon::nodes::NodeSystem(), maxon::Id(), grouped) iferr_return;
			folder.SetValue(maxon::NODE::BASE::NAME, "Folder"_s) iferr_return;
			SetNodePlace(folder, x / PLACE_SCALE, y / PLACE_SCALE);
			made.Append(folder.GetPath().ToString()) iferr_return;
			return maxon::OK;
		});
}

maxon::Result<void> MaterialGraph::DissolveFolder(const PanelGraph& graph, maxon::Int index, NodeKeys& made)
{
	return Change([&](const maxon::nodes::NodesGraphModelRef& model) -> maxon::Result<void>
		{
			iferr_scope;
			StorePlaces(model, graph, maxon::BaseArray<maxon::Int>()) iferr_return;
			const maxon::GraphNode folder = FindNode(model, index) iferr_return;
			const auto ids = model.Ungroup(folder) iferr_return;
			const maxon::GraphNode root = model.GetViewRoot();
			for (const auto& id : ids)
			{
				const maxon::GraphNode node = root.FindChild(id.GetValue()) iferr_return;
				if (node.IsValid())
				{
					made.Append(node.GetPath().ToString()) iferr_return;
				}
			}
			return maxon::OK;
		});
}

maxon::Result<void> MaterialGraph::Drop(const PanelGraph& graph, const cinema::AtomArray& things, maxon::Float x, maxon::Float y, NodeKeys& made)
{
	iferr_scope;
	maxon::BaseArray<cinema::BaseObject*> objects;
	for (cinema::Int32 i = 0; i < things.GetCount(); ++i)
	{
		cinema::C4DAtom* const thing = things.GetIndex(i);
		if (!thing || !thing->IsInstanceOf(Tbaselist2d))
			continue;
		if (thing->IsInstanceOf(Obase))
		{
			objects.Append(static_cast<cinema::BaseObject*>(thing)) iferr_return;
			continue;
		}
		const cinema::BaseList2D* const other = static_cast<cinema::BaseList2D*>(thing);
		ApplicationOutput("Cycles Render: node graph: no node can refer to \"@\" (@) yet; only objects can be dropped, for a Texture Coordinate node.", other->GetName(), other->GetTypeName());
		cinema::StatusSetText("Cycles Render: only objects can be dropped on the node graph so far."_s);
	}
	if (objects.IsEmpty())
		return maxon::OK;
	ApplicationOutput("Cycles Render: node graph: a dropped object makes a Texture Coordinate node that uses its axes (the output Object). Its position as a value, particle data and MoGraph colour have no node yet.");
	return Change([&](const maxon::nodes::NodesGraphModelRef& model) -> maxon::Result<void>
		{
			iferr_scope;
			StorePlaces(model, graph, maxon::BaseArray<maxon::Int>()) iferr_return;
			maxon::Float top = y;
			for (cinema::BaseObject* const object : objects)
			{
				const maxon::GraphNode node = model.AddChild(maxon::Id(), maxon::Id(TEXTURE_COORDINATE)) iferr_return;
				const maxon::GraphNode inputs = node.GetInputs() iferr_return;
				const maxon::GraphNode port = inputs.FindChild(maxon::Id(OBJECT_PORT)) iferr_return;
				if (!port.IsValid())
					return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "the Texture Coordinate node has no object"_s);
				const maxon::Uuid link = MakeObjectLink(GetMaterial(), object) iferr_return;
				port.SetPortValue(link) iferr_return;
				SetNodePlace(node, x / PLACE_SCALE, top / PLACE_SCALE);
				top += 340.0;
				made.Append(node.GetPath().ToString()) iferr_return;
			}
			return maxon::OK;
		});
}

// Whether Cinema 4D reads @p file as a picture: asked by reading it, since a name can say anything.
static maxon::Bool IsPicture(const maxon::Url& file)
{
	if (IsMovieFile(file.GetName()))
		return true;
	cinema::AutoAlloc<cinema::BaseBitmap> picture;
	return picture && picture->Init(cinema::MaxonConvert(file)) == cinema::IMAGERESULT::OK;
}

// A picture to drop, and what it is: one of a sequence or of UDIM tiles, a movie.
struct DroppedPicture
{
	maxon::Url file;
	DetectedImage found;
};

// Puts @p picture into a node that holds one, with the settings of its sequence, or with nothing left of one the node had.
static maxon::Result<void> SetPicture(const maxon::GraphNode& node, const DroppedPicture& picture)
{
	iferr_scope;
	const maxon::GraphNode inputs = node.GetInputs() iferr_return;
	const maxon::GraphNode port = inputs.FindChild(maxon::Id(IMAGE_PORT)) iferr_return;
	if (!port.IsValid())
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "the node has no picture file"_s);
	port.SetPortValue(picture.file) iferr_return;
	return SetImageSequence(node, MakeImageSequence(picture.found, cinema::GetActiveDocument()));
}

// Wires @p output of @p from into @p input of @p to, both named by their ids.
static maxon::Result<void> WirePorts(const maxon::GraphNode& from, const maxon::Char* output, const maxon::GraphNode& to, const maxon::Char* input)
{
	iferr_scope;
	const maxon::GraphNode outputs = from.GetOutputs() iferr_return;
	const maxon::GraphNode source = outputs.FindChild(maxon::Id(output)) iferr_return;
	const maxon::GraphNode inputs = to.GetInputs() iferr_return;
	const maxon::GraphNode target = inputs.FindChild(maxon::Id(input)) iferr_return;
	if (!source.IsValid() || !target.IsValid())
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "a new node lacks a port"_s);
	return source.Connect(target);
}

maxon::Result<void> MaterialGraph::DropFiles(const PanelGraph& graph, const maxon::BaseArray<maxon::Url>& files, const PictureTarget& target, const maxon::BaseArray<maxon::Vector2d>& places, NodeKeys& made)
{
	iferr_scope;
	maxon::BaseArray<DroppedPicture> pictures;
	for (const maxon::Url& file : files)
	{
		if (IsPicture(file))
		{
			DroppedPicture picture;
			picture.file = file;
			picture.found = DetectImage(file) iferr_return;
			// Several files of one sequence, or of one set of tiles, are one picture.
			const DetectedImage& found = picture.found;
			maxon::Bool known = false;
			for (const DroppedPicture& other : pictures)
				known = known || (found.key.IsPopulated() && other.found.key == found.key);
			if (known)
				continue;
			if (found.text.IsPopulated())
			{
				const maxon::String said = FormatString("\"@\" is @.", file.GetName(), found.text);
				ApplicationOutput("Cycles Render: node graph: @ @", said, found.source == IMAGESOURCE::TILED ? "For a file per frame set the Source of its node to Image Sequence."_s :
					"Its first picture shows at the document's first frame (Start Frame on the node)."_s);
				cinema::StatusSetText("Cycles Render: "_s + said);
			}
			pictures.Append(std::move(picture)) iferr_return;
			continue;
		}
		ApplicationOutput("Cycles Render: node graph: \"@\" is no picture Cinema 4D can read; no node was made for it.", file.GetName());
		cinema::StatusSetText("Cycles Render: a dropped file is no picture."_s);
	}
	if (pictures.IsEmpty())
		return maxon::OK;
	return Change([&](const maxon::nodes::NodesGraphModelRef& model) -> maxon::Result<void>
		{
			iferr_scope;
			StorePlaces(model, graph, maxon::BaseArray<maxon::Int>()) iferr_return;
			maxon::Int next = 0;
			for (maxon::Int i = 0; i < pictures.GetCount(); ++i)
			{
				if (i == 0 && target.node != NOTOK)
				{
					const maxon::GraphNode holder = FindNode(model, target.node) iferr_return;
					SetPicture(holder, pictures[i]) iferr_return;
					continue;
				}
				const maxon::Vector2d place = places[next++];
				const maxon::GraphNode node = model.AddChild(maxon::Id(), maxon::Id(CYCLES_IMAGE_NODE_ID)) iferr_return;
				SetPicture(node, pictures[i]) iferr_return;
				SetNodePlace(node, place.x / PLACE_SCALE, place.y / PLACE_SCALE);
				made.Append(node.GetPath().ToString()) iferr_return;
				PICTUREUSE use = PICTUREUSE::COLOR;
				if (i > 0 || !target.input.IsValid() || !FindPictureUse(graph.nodes[target.input.node], graph.GetRow(target.input), use))
					continue;
				// Numbers are read as they are in the file ("Non-Color").
				if (use != PICTUREUSE::COLOR && use != PICTUREUSE::ALPHA)
				{
					const maxon::GraphNode settings = node.GetInputs() iferr_return;
					const maxon::GraphNode space = settings.FindChild(maxon::Id("prop.image_colorspace")) iferr_return;
					space.SetPortValue(maxon::Id("DATA")) iferr_return;
				}
				maxon::GraphNode last = node;
				const maxon::Char* output = use == PICTUREUSE::ALPHA ? "out.alpha" : "out.color";
				if (use == PICTUREUSE::NORMAL || use == PICTUREUSE::DISPLACEMENT)
				{
					const maxon::Bool normal = use == PICTUREUSE::NORMAL;
					last = model.AddChild(maxon::Id(), maxon::Id(normal ? NORMAL_MAP : DISPLACEMENT)) iferr_return;
					SetNodePlace(last, (place.x + NODE_COLUMN) / PLACE_SCALE, place.y / PLACE_SCALE);
					WirePorts(node, output, last, normal ? "in.color" : "in.height") iferr_return;
					output = normal ? "out.normal" : "out.displacement";
					made.Append(last.GetPath().ToString()) iferr_return;
				}
				const maxon::GraphNode to = FindPort(model, graph, target.input) iferr_return;
				to.RemoveConnections(maxon::PORT_DIR::INPUT) iferr_return;
				const maxon::GraphNode outputs = last.GetOutputs() iferr_return;
				const maxon::GraphNode from = outputs.FindChild(maxon::Id(output)) iferr_return;
				if (!from.IsValid())
					return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "a new node lacks an output"_s);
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

maxon::Result<void> GetAddableCyclesNodes(const SOCKET* match, ROWSIDE side, maxon::BaseArray<AddableNode>& nodes)
{
	iferr_scope;
	auto add = [&nodes](const CyclesNode& node) -> maxon::Result<void>
	{
		iferr_scope;
		AddableNode entry;
		entry.id = maxon::String(node.asset);
		entry.label = maxon::String(node.label);
		entry.tag = TagOf(node.tag);
		// By name, as the entries of a menu.
		maxon::Int at = nodes.GetCount();
		while (at > 0 && nodes[at - 1].label.Compare(entry.label) == maxon::COMPARERESULT::GREATER)
			--at;
		nodes.Insert(at, std::move(entry)) iferr_return;
		return maxon::OK;
	};
	for (const CyclesNode& node : GetCyclesNodes())
	{
		if (!match || FindFitting(node, *match, side))
		{
			add(node) iferr_return;
		}
	}
	// (Not in the table. A new one has no socket for a wire yet.)
	if (!match)
	{
		const OslInterface* const script = OslInterface::Get(maxon::String()) iferr_return;
		add(script->node) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> MaterialGraph::AddNode(const PanelGraph& graph, const maxon::String& id, maxon::Float x, maxon::Float y, const RowRef& wireFrom, const maxon::BaseArray<PanelWire>& remove, NodeKeys& made)
{
	return Change([&](const maxon::nodes::NodesGraphModelRef& model) -> maxon::Result<void>
		{
			iferr_scope;
			const maxon::Id asset = MakeId(id) iferr_return;
			const CyclesNode* const definition = FindCyclesNode(asset);
			// The first Material Output of a graph is its active one.
			maxon::Bool first = asset == maxon::Id(CYCLES_OUTPUT_NODE_ID);
			if (first)
			{
				const maxon::nodes::NodesGraphModelRef whole = static_cast<cinema::NodeMaterial*>(GetMaterial())->GetGraph(maxon::Id(CYCLES_NODESPACE_ID)) iferr_return;
				whole.GetViewRoot().GetInnerNodes(maxon::NODE_KIND::NODE, false, [&](const maxon::GraphNode& other) -> maxon::Result<maxon::Bool>
					{
						iferr_scope;
						const maxon::Id own = AssetOf(other) iferr_return;
						first = first && own != asset;
						return first;
					}) iferr_return;
			}
			const maxon::GraphNode node = model.AddChild(maxon::Id(), asset) iferr_return;
			if (first)
			{
				SetCyclesActiveOutput(node, true) iferr_return;
			}
			SetNodePlace(node, x / PLACE_SCALE, y / PLACE_SCALE);
			made.Append(node.GetPath().ToString()) iferr_return;
			StorePlaces(model, graph, maxon::BaseArray<maxon::Int>()) iferr_return;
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
			// (From the place for new ones: an input or output of the folder like the socket.)
			const maxon::GraphNode end = (row.fresh ? AddFolderPort(model, SocketRow(*socket, forward ? ROWSIDE::INPUT : ROWSIDE::OUTPUT), forward ? BORDER::INPUTS : BORDER::OUTPUTS) : FindPort(model, graph, wireFrom)) iferr_return;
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
