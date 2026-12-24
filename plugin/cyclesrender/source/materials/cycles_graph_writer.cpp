// SPDX-License-Identifier: Apache-2.0
// A translated material written as a material of Cycles nodes (cycles_graph_writer.h).
//
// Reading order: the values of the NodeGraph's JSON (session/json_reader.h) and how they are fitted to a
// port as the bridge fits them to a socket (bridge/c4d_bridge/scene/materials.py, _set_default); the plan (GraphPlan: every
// node, setting, value and wire resolved against the table before anything is made, so that the report is whole and an
// empty material is refused before it exists); then the structured values (images, Color Ramp, curves, texel sizes); then
// the material itself (BuildMaterial), the places of its nodes (PlaceNodes) and WriteCyclesMaterial. Each value is written in
// the type the reader reads it in (cycles_node_material.cpp), so that reading the material back gives the graph it was made of.

#include "c4d.h"
#include "c4d_basematerial.h"
#include "maxon/datadescription_nodes.h"
#include "maxon/derived_nodeattributes.h"
#include "maxon/graph.h"
#include "maxon/hashmap.h"
#include "maxon/nodesgraph.h"
#include "maxon/splinemapper.h"
#include "maxon/url.h"

#include "../nodespace/cycles_nodes.h"
#include "../nodespace/node_place.h"
#include "../session/json_reader.h"
#include "../sdk_compat.h"
#include "cycles_graph_writer.h"

namespace cyclesrender
{

// ---- Values of the NodeGraph's JSON ----------------------------------------------------------------------------------

// A value of the NodeGraph's JSON (session/json_reader.h): the tree and the value's index in it.
struct JsonValue
{
	const JsonTree* tree = nullptr;
	maxon::Int index = NOTOK;

	JsonTree::KIND Kind() const { return tree->Kind(index); }
	maxon::Bool IsNumber() const { return Kind() == JsonTree::KIND::NUMBER || Kind() == JsonTree::KIND::SWITCH; }
	maxon::Float64 Number() const { return tree->Number(index); }
	maxon::Bool IsText() const { return Kind() == JsonTree::KIND::TEXT; }
	const maxon::String& Text() const { return tree->Text(index); }
	maxon::Bool IsList() const { return Kind() == JsonTree::KIND::LIST; }
	maxon::Bool IsObject() const { return Kind() == JsonTree::KIND::OBJECT; }
	maxon::Int Count() const { return tree->Count(index); }
	JsonValue Item(maxon::Int i) const { return JsonValue { tree, tree->Item(index, i) }; }
	JsonValue Member(const maxon::String& key) const { return JsonValue { tree, tree->Member(index, key) }; }
	maxon::String Source() const { return tree->Source(index); }
};

// The members of an object, each name once: where a name is given twice the last counts, as Python's json reads the request.
static maxon::Result<maxon::BaseArray<maxon::Int>> Members(const JsonTree& tree, maxon::Int object)
{
	iferr_scope;
	maxon::BaseArray<maxon::Int> members;
	for (maxon::Int member = tree.First(object); member != NOTOK; member = tree.Next(member))
	{
		maxon::Bool later = false;
		for (maxon::Int other = tree.Next(member); other != NOTOK && !later; other = tree.Next(other))
			later = tree.Key(other) == tree.Key(member);
		if (!later)
		{
			members.Append(member) iferr_return;
		}
	}
	return members;
}

// ---- The plan --------------------------------------------------------------------------------------------------------

// A value for one port, in the type the reader reads it in (cycles_node_material.cpp, PropertyJson and the inputs).
struct PortValue
{
	maxon::Char kind = 0;             ///< the table's kind: e b i f c v t u k
	maxon::Float64 number = 0.0;      ///< b i f
	maxon::Vector vector;             ///< c v
	maxon::String text;               ///< e (the option) t
	maxon::Url url;                   ///< u
	maxon::SplineMapper spline;       ///< k
};

struct PlannedValue
{
	const maxon::Char* port = nullptr;
	PortValue value;
};

struct PlannedNode
{
	maxon::Int index = NOTOK;                   ///< in the NodeGraph; NOTOK for an Attribute node added for a read
	const CyclesNode* definition = nullptr;     ///< nullptr: left out, with its wires
	maxon::BaseArray<PlannedValue> values;
	maxon::String name;                         ///< the node's name in the editor (a label), or empty
	maxon::String comment;                      ///< shown under the node, or empty
	maxon::String attribute;                    ///< an Attribute node's attribute_name
	maxon::GraphNode made;                      ///< once made (BuildMaterial)
};

struct PlannedWire
{
	maxon::Int from = NOTOK;                    ///< planned nodes
	const maxon::Char* fromPort = nullptr;
	maxon::Int to = NOTOK;
	const maxon::Char* toPort = nullptr;
	maxon::Int toSocket = NOTOK;                ///< index of the input in the table, for the places
};

// The node types whose inputs a translation names by their position (NodeGraph::Link with an index): Mix Shader 1 and 2,
// Add Shader 0 and 1. The table lists a node's inputs in Blender's order but leaves some of some nodes out
// (tools/make_nodes.py: unsupported kinds, "Weight"), so a position is taken only where nothing is left out; checked for
// these two (3 and 2 inputs, all in the table).
static maxon::Bool TakesSocketIndex(const CyclesNode& node)
{
	const maxon::CString type(node.type);
	return type == "ShaderNodeMixShader"_cs || type == "ShaderNodeAddShader"_cs;
}

static const CyclesProperty* FindProperty(const CyclesNode& node, const maxon::String& identifier)
{
	for (maxon::Int i = 0; i < node.propertyCount; ++i)
	{
		if (identifier == maxon::String(node.properties[i].identifier))
			return &node.properties[i];
	}
	return nullptr;
}

// A socket by Blender's identifier, else by the name the node shows, where exactly one socket has it (the bridge takes the
// name of an enabled socket; the writer cannot know which are enabled before the node exists, so it takes no guess).
static const CyclesSocket* FindSocket(const CyclesSocket* sockets, maxon::Int count, const maxon::String& name, maxon::Int* index = nullptr)
{
	for (maxon::Int i = 0; i < count; ++i)
	{
		if (name == maxon::String(sockets[i].identifier))
		{
			if (index)
				*index = i;
			return &sockets[i];
		}
	}
	const CyclesSocket* found = nullptr;
	for (maxon::Int i = 0; i < count; ++i)
	{
		if (name != maxon::String(sockets[i].label))
			continue;
		if (found)
			return nullptr;
		found = &sockets[i];
		if (index)
			*index = i;
	}
	return found;
}

// The options of a dropdown ("IDENTIFIER|Label;IDENTIFIER|Label|503") as (identifier, label).
static maxon::Result<maxon::BaseArray<maxon::Tuple<maxon::String, maxon::String>>> Options(const CyclesProperty& property)
{
	iferr_scope;
	maxon::BaseArray<maxon::Tuple<maxon::String, maxon::String>> options;
	maxon::BaseArray<maxon::String> items;
	maxon::String(property.items).Split(";"_s, true, items) iferr_return;
	for (const maxon::String& item : items)
	{
		maxon::BaseArray<maxon::String> parts;
		item.Split("|"_s, true, parts) iferr_return;
		if (parts.IsEmpty())
			continue;
		maxon::Tuple<maxon::String, maxon::String> option;
		option.first = parts[0];
		option.second = parts.GetCount() > 1 ? parts[1] : parts[0];
		options.Append(std::move(option)) iferr_return;
	}
	return options;
}

// Whether @p option is one of the options of a dropdown.
static maxon::Bool HasOption(const CyclesProperty& property, const maxon::String& option)
{
	iferr (const auto options = Options(property))
		return false;
	for (const auto& one : options)
	{
		if (one.first == option)
			return true;
	}
	return false;
}

// The option of a dropdown whose label is @p label, or empty.
static maxon::String OptionLabelled(const CyclesProperty& property, const maxon::String& label)
{
	iferr (const auto options = Options(property))
		return maxon::String();
	for (const auto& one : options)
	{
		if (one.second == label)
			return one.first;
	}
	return maxon::String();
}

// What the plan of one material is made of, and how it is made: every node, value and wire of the NodeGraph resolved
// against the table, and what has no place collected for the report.
class GraphPlan
{
public:
	GraphPlan(MaterialExporter& exporter, const TranslatedMaterial& translated, const CyclesGraphOptions& options, ConvertReport& report)
		: _exporter(exporter), _translated(translated), _options(options), _report(report) { }

	maxon::Result<void> Make();

	maxon::BaseArray<PlannedNode> nodes;
	maxon::BaseArray<PlannedWire> wires;
	maxon::Int output = NOTOK;          ///< the planned Material Output (a world's: its World Output); of several the first with something wired in

private:
	maxon::Result<void> Note(const maxon::String& text);
	maxon::String NodeName(const PlannedNode& node) const;
	maxon::Result<void> Values(PlannedNode& node);
	maxon::Result<void> Property(PlannedNode& node, const maxon::String& name, const JsonValue& value);
	maxon::Result<void> Input(PlannedNode& node, const maxon::String& name, const JsonValue& value);
	maxon::Result<void> OutputValue(PlannedNode& node, const maxon::String& name, const JsonValue& value);
	maxon::Result<void> Wires();
	maxon::Result<void> MaterialSettings();
	maxon::Result<void> Reads();
	maxon::Bool FitProperty(const CyclesProperty& property, const JsonValue& value, PortValue& out) const;
	maxon::Result<maxon::Bool> FitSocket(PlannedNode& node, maxon::Char kind, const JsonValue& value, PortValue& out);
	maxon::Result<maxon::Bool> Numbers(PlannedNode& node, const JsonValue& value, maxon::BaseArray<maxon::Float64>& numbers, maxon::Bool& isList);
	maxon::Result<maxon::Float64> Texel(PlannedNode& node, const JsonValue& placeholder);
	maxon::Result<void> Image(PlannedNode& node, const JsonValue& value);
	maxon::Result<void> Sequence(PlannedNode& node, const ImageSequence& sequence);
	maxon::Result<maxon::Url> ImageUrl(const maxon::String& path) const;
	maxon::Result<void> Ramp(PlannedNode& node, const JsonValue& value);
	maxon::Result<void> Curves(PlannedNode& node, const JsonValue& value);
	maxon::Result<void> Set(PlannedNode& node, const maxon::Char* identifier, const PortValue& value);

	MaterialExporter& _exporter;
	const TranslatedMaterial& _translated;
	const CyclesGraphOptions& _options;
	ConvertReport& _report;
	maxon::HashMap<maxon::String, maxon::Tuple<maxon::Int32, maxon::Int32>> _sizes;   ///< image id -> its size (Texel)
};

maxon::Result<void> GraphPlan::Note(const maxon::String& text)
{
	iferr_scope;
	const maxon::String line = FormatString("Material \"@\": @", _translated.name, text);
	if (!_report.lines.Contains(line))
	{
		_report.lines.Append(line) iferr_return;
	}
	return maxon::OK;
}

// How the report names a node: by the label the node space gives it, else Blender's type.
maxon::String GraphPlan::NodeName(const PlannedNode& node) const
{
	if (node.definition)
		return maxon::String(node.definition->label);
	return node.index != NOTOK ? _translated.graph.GetNodeType(node.index) : "Attribute"_s;
}

maxon::Result<void> GraphPlan::Set(PlannedNode& node, const maxon::Char* identifier, const PortValue& value)
{
	iferr_scope;
	const CyclesProperty* const property = FindProperty(*node.definition, maxon::String(identifier));
	if (!property)
		return maxon::OK;
	PlannedValue planned;
	planned.port = property->port;
	planned.value = value;
	planned.value.kind = property->kind;
	node.values.Append(std::move(planned)) iferr_return;
	return maxon::OK;
}

maxon::Result<void> GraphPlan::Make()
{
	iferr_scope;
	const NodeGraph& graph = _translated.graph;
	for (maxon::Int i = 0; i < graph.GetNodeCount(); ++i)
	{
		PlannedNode node;
		node.index = i;
		if (graph.GetNodeGroup(i).IsPopulated())
		{
			Note(FormatString("the node group \"@\" has no Cycles node; it is left out, and what it is wired into takes its own value.", graph.GetNodeGroup(i))) iferr_return;
		}
		else
		{
			node.definition = FindCyclesNodeByType(graph.GetNodeType(i));
			if (!node.definition)
			{
				Note(FormatString("Blender's @ node has no Cycles node; it is left out, and what it is wired into takes its own value.", graph.GetNodeType(i))) iferr_return;
			}
		}
		if (node.definition)
		{
			if (_options.names)
			{
				// The innermost of the label's parts ("Color / Fusion / Noise": Noise), what the node was made for.
				const maxon::String& label = graph.GetNodeLabel(i);
				maxon::Int slash = NOTOK;
				node.name = label.FindLast(" / "_s, &slash) ? label.GetPart(slash + 3, label.GetLength() - slash - 3) : label;
			}
			if (output == NOTOK && maxon::CString(node.definition->type) == (_options.world ? "ShaderNodeOutputWorld"_cs : "ShaderNodeOutputMaterial"_cs))
				output = nodes.GetCount();
			Values(node) iferr_return;
		}
		nodes.Append(std::move(node)) iferr_return;
	}
	Wires() iferr_return;
	// A graph of a translation has one output. One read from a Cycles Render Scene can have several (Blender allows one
	// per engine), and the first may stand unwired: the one that shows something counts.
	auto isWired = [this](maxon::Int node) -> maxon::Bool
	{
		for (const PlannedWire& wire : wires)
		{
			if (wire.to == node)
				return true;
		}
		return false;
	};
	if (output != NOTOK && !isWired(output))
	{
		for (maxon::Int i = output + 1; i < nodes.GetCount(); ++i)
		{
			if (nodes[i].definition == nodes[output].definition && isWired(i))
			{
				output = i;
				break;
			}
		}
	}
	MaterialSettings() iferr_return;
	Reads() iferr_return;
	return maxon::OK;
}

maxon::Result<void> GraphPlan::Values(PlannedNode& node)
{
	iferr_scope;
	const NodeGraph& graph = _translated.graph;
	const NodeGraph::PART parts[3] = { NodeGraph::PART::PROPERTIES, NodeGraph::PART::INPUTS, NodeGraph::PART::OUTPUTS };
	for (const NodeGraph::PART part : parts)
	{
		JsonTree tree;
		tree.Parse(graph.GetNodeJson(node.index, part)) iferr_return;
		const maxon::BaseArray<maxon::Int> members = Members(tree, 0) iferr_return;
		for (const maxon::Int member : members)
		{
			const JsonValue value { &tree, member };
			if (part == NodeGraph::PART::PROPERTIES)
			{
				Property(node, tree.Key(member), value) iferr_return;
			}
			else if (part == NodeGraph::PART::INPUTS)
			{
				Input(node, tree.Key(member), value) iferr_return;
			}
			else
			{
				OutputValue(node, tree.Key(member), value) iferr_return;
			}
		}
	}
	return maxon::OK;
}

maxon::Result<void> GraphPlan::Property(PlannedNode& node, const maxon::String& name, const JsonValue& value)
{
	iferr_scope;
	if (name == "image"_s)
		return Image(node, value);
	if (name == "color_ramp"_s)
		return Ramp(node, value);
	if (name == "mapping"_s)
		return Curves(node, value);
	const CyclesProperty* const property = FindProperty(*node.definition, name);
	if (!property || property->kind == 'u' || property->kind == 'k' || property->kind == 'o' || name.Find(":"_s, nullptr))
	{
		// (An object of Blender's scene, "object": only the reader writes it, a translator never; prefixed names are the
		// plugin's own and never come from a translator.)
		return Note(FormatString("the setting \"@\" of the @ node has no place in the Cycles node; it keeps its default.", name, NodeName(node)));
	}
	PortValue fitted;
	if (!FitProperty(*property, value, fitted))
	{
		return Note(FormatString("@ for @ of the @ node is no value the Cycles node can hold; its default is used.", value.Source(), maxon::String(property->label),
			NodeName(node)));
	}
	if (maxon::CString(node.definition->type) == "ShaderNodeAttribute"_cs && name == "attribute_name"_s)
		node.attribute = fitted.text;
	return Set(node, property->identifier, fitted);
}

// A setting's value as Blender's property takes it: an option of the dropdown, a text, a number (a whole number cut off, as
// Python's int() does; a switch the number's truth), three numbers for a colour or a vector.
maxon::Bool GraphPlan::FitProperty(const CyclesProperty& property, const JsonValue& value, PortValue& out) const
{
	out.kind = property.kind;
	switch (property.kind)
	{
		case 'e':
			out.text = value.Text();
			return value.IsText() && HasOption(property, out.text);
		case 't':
			out.text = value.Text();
			return value.IsText();
		case 'b':
		case 'i':
		case 'f':
		{
			if (!value.IsNumber())
				return false;
			const maxon::Float64 number = value.Number();
			out.number = property.kind == 'i' ? maxon::Float64(maxon::Int64(number)) : property.kind == 'b' ? (number != 0.0 ? 1.0 : 0.0) : number;
			return true;
		}
		case 'c':
		case 'v':
		{
			if (!value.IsList() || value.Count() < 3)
				return false;
			for (maxon::Int i = 0; i < 3; ++i)
			{
				const JsonValue item = value.Item(i);
				if (!item.IsNumber())
					return false;
				out.vector[i] = item.Number();
			}
			return true;
		}
		default:
			return false;
	}
}

maxon::Result<void> GraphPlan::Input(PlannedNode& node, const maxon::String& name, const JsonValue& value)
{
	iferr_scope;
	const CyclesSocket* const socket = FindSocket(node.definition->inputs, node.definition->inputCount, name);
	if (!socket)
		return Note(FormatString("the @ node has no input \"@\" in the Cycles node space; its value is left out.", NodeName(node), name));
	if (socket->kind == 's')
		return maxon::OK;   // a shader input holds no value of its own, in Blender as here
	PortValue fitted;
	const maxon::Bool fits = FitSocket(node, socket->kind, value, fitted) iferr_return;
	if (!fits)
	{
		return Note(FormatString("the @ input of the @ node cannot take @; it keeps its default.", maxon::String(socket->label), NodeName(node), value.Source()));
	}
	PlannedValue planned;
	planned.port = socket->port;
	planned.value = std::move(fitted);
	planned.value.kind = socket->kind;
	node.values.Append(std::move(planned)) iferr_return;
	return maxon::OK;
}

// A socket's value fitted to the socket as the bridge fits it (materials.py, _set_default): a list into a number takes its
// first element, a colour of four numbers loses the fourth, a vector of two gets a 0, a number into a whole number is cut
// off, anything into a switch is its truth. A number into a colour or a vector Blender refuses (bad_request): not fitted.
maxon::Result<maxon::Bool> GraphPlan::FitSocket(PlannedNode& node, maxon::Char kind, const JsonValue& value, PortValue& out)
{
	iferr_scope;
	out.kind = kind;
	if (kind == 't')
	{
		out.text = value.Text();
		return value.IsText();
	}
	maxon::BaseArray<maxon::Float64> numbers;
	maxon::Bool isList = false;
	const maxon::Bool read = Numbers(node, value, numbers, isList) iferr_return;
	if (!read)
		return false;
	switch (kind)
	{
		case 'f':
		case 'i':
		case 'b':
		{
			if (numbers.IsEmpty())
				return false;
			const maxon::Float64 number = numbers[0];
			out.number = kind == 'i' ? maxon::Float64(maxon::Int64(number)) : kind == 'b' ? (number != 0.0 ? 1.0 : 0.0) : number;
			return true;
		}
		case 'c':
		case 'v':
		{
			if (!isList)
				return false;
			for (maxon::Int i = 0; i < 3; ++i)
				out.vector[i] = i < numbers.GetCount() ? numbers[i] : 0.0;
			return true;
		}
		default:
			return false;
	}
}

// The numbers of a value: one for a number or a switch, each item's for a list; a number Blender fills in ({"image": id, "is":
// "texel_width"}) is resolved now from the picture's size, and frozen.
maxon::Result<maxon::Bool> GraphPlan::Numbers(PlannedNode& node, const JsonValue& value, maxon::BaseArray<maxon::Float64>& numbers, maxon::Bool& isList)
{
	iferr_scope;
	isList = value.IsList();
	const maxon::Int count = isList ? value.Count() : 1;
	for (maxon::Int i = 0; i < count; ++i)
	{
		const JsonValue item = isList ? value.Item(i) : value;
		if (item.IsNumber())
		{
			numbers.Append(item.Number()) iferr_return;
		}
		else if (item.IsObject())
		{
			const maxon::Float64 texel = Texel(node, item) iferr_return;
			numbers.Append(texel) iferr_return;
		}
		else
		{
			return false;
		}
	}
	return true;
}

maxon::Result<maxon::Float64> GraphPlan::Texel(PlannedNode& node, const JsonValue& placeholder)
{
	iferr_scope;
	const maxon::String id = placeholder.Member("image"_s).Text();
	const maxon::String what = placeholder.Member("is"_s).Text();
	const ImageInfo* const image = _exporter.FindImage(id);
	maxon::Tuple<maxon::Int32, maxon::Int32> size(0, 0);
	if (const maxon::Tuple<maxon::Int32, maxon::Int32>* const known = _sizes.FindValue(id))
	{
		size = *known;
	}
	else
	{
		if (image && image->width > 0 && image->height > 0)
		{
			size = maxon::Tuple<maxon::Int32, maxon::Int32>(image->width, image->height);
		}
		else if (image)
		{
			// A file: opened to know its size (a cheaper way, the file's header alone, was not looked for).
			cinema::AutoAlloc<cinema::BaseBitmap> bitmap;
			if (bitmap && bitmap->Init(cinema::Filename(image->path)) == cinema::IMAGERESULT::OK)
				size = maxon::Tuple<maxon::Int32, maxon::Int32>(bitmap->GetBw(), bitmap->GetBh());
		}
		_sizes.Insert(id, size) iferr_return;
		FrozenTexel texel;
		texel.image = id;
		texel.path = image ? image->path : maxon::String();
		texel.width = size.first;
		texel.height = size.second;
		_report.texels.Append(std::move(texel)) iferr_return;
	}
	const maxon::String file = image ? cinema::Filename(image->path).GetFileString() : id;
	if (size.first <= 0 || size.second <= 0 || (what != "texel_width"_s && what != "texel_height"_s))
	{
		// As Blender does for an image it cannot load (materials.py, _resolve).
		Note(FormatString("the @ node steps one texel of \"@\", which could not be read; 0 is written instead.", NodeName(node), file)) iferr_return;
		return 0.0;
	}
	node.comment = FormatString("One texel of @, @ x @, as at conversion", file, size.first, size.second);
	return what == "texel_height"_s ? 1.0 / maxon::Float64(size.second) : 1.0 / maxon::Float64(size.first);
}

maxon::Result<void> GraphPlan::OutputValue(PlannedNode& node, const maxon::String& name, const JsonValue& value)
{
	iferr_scope;
	const CyclesProperty* const property = FindProperty(*node.definition, "output:"_s + name);
	if (!property)
		return Note(FormatString("the @ node keeps no value on its output \"@\" in the Cycles node space; it is left out.", NodeName(node), name));
	PortValue fitted;
	maxon::Bool fits = false;
	if (property->kind == 'c' || property->kind == 'v' || property->kind == 'f')
	{
		// As the bridge fits a socket's value (an RGB node's colour may come with an alpha: the node keeps three).
		fits = FitSocket(node, property->kind, value, fitted) iferr_return;
	}
	else
	{
		fits = FitProperty(*property, value, fitted);
	}
	if (!fits)
		return Note(FormatString("the @ node cannot keep @ on its output \"@\"; its default is used.", NodeName(node), value.Source(), name));
	return Set(node, property->identifier, fitted);
}

maxon::Result<void> GraphPlan::Wires()
{
	iferr_scope;
	const NodeGraph& graph = _translated.graph;
	for (maxon::Int i = 0; i < graph.GetLinkCount(); ++i)
	{
		const NodeGraph::Connection& link = graph.GetLink(i);
		if (link.from.node < 0 || link.from.node >= nodes.GetCount() || link.toNode < 0 || link.toNode >= nodes.GetCount())
			continue;
		const PlannedNode& from = nodes[link.from.node];
		const PlannedNode& to = nodes[link.toNode];
		if (!from.definition || !to.definition)
			continue;   // left out with its wires, and named
		const CyclesSocket* const out = FindSocket(from.definition->outputs, from.definition->outputCount, link.from.socket);
		const CyclesSocket* in = nullptr;
		maxon::Int inIndex = NOTOK;
		if (link.toSocketIndex != NOTOK)
		{
			if (TakesSocketIndex(*to.definition) && link.toSocketIndex >= 0 && link.toSocketIndex < to.definition->inputCount)
			{
				inIndex = link.toSocketIndex;
				in = &to.definition->inputs[inIndex];
			}
		}
		else
		{
			in = FindSocket(to.definition->inputs, to.definition->inputCount, link.toSocket, &inIndex);
		}
		if (!out || !in)
		{
			const maxon::String target = link.toSocketIndex != NOTOK ? FormatString("input number @", link.toSocketIndex) : "\""_s + link.toSocket + "\""_s;
			Note(FormatString("the wire from \"@\" of the @ node into @ of the @ node has no place in the Cycles node space; it is left out, and the input takes its own value.",
				link.from.socket, NodeName(from), target, NodeName(to))) iferr_return;
			continue;
		}
		PlannedWire wire;
		wire.from = link.from.node;
		wire.fromPort = out->port;
		wire.to = link.toNode;
		wire.toPort = in->port;
		wire.toSocket = inIndex;
		// A second wire into an input replaces the first, as Blender's links.new does.
		for (maxon::Int k = wires.GetCount() - 1; k >= 0; --k)
		{
			if (wires[k].to == wire.to && maxon::CString(wires[k].toPort) == maxon::CString(wire.toPort))
			{
				wires.Erase(k) iferr_return;
			}
		}
		wires.Append(wire) iferr_return;
	}
	// A value on a wired input is not written: Blender ignores it, and the reader writes the wire instead.
	for (const PlannedWire& wire : wires)
	{
		PlannedNode& to = nodes[wire.to];
		for (maxon::Int k = to.values.GetCount() - 1; k >= 0; --k)
		{
			if (maxon::CString(to.values[k].port) == maxon::CString(wire.toPort))
			{
				to.values.Erase(k) iferr_return;
			}
		}
	}
	return maxon::OK;
}

// The material's own settings (the item's `props`) are settings of the Material Output here: of every one of them, since
// the reader takes them from the output that counts for the engine that renders.
maxon::Result<void> GraphPlan::MaterialSettings()
{
	iferr_scope;
	const CyclesMaterialSettings& settings = _translated.settings;
	for (maxon::Int i = 0; i < settings.names.GetCount(); ++i)
	{
		const maxon::String name(settings.names[i]);
		const CyclesProperty* const property = output != NOTOK ? FindProperty(*nodes[output].definition, "material:"_s + name) : nullptr;
		if (!property)
		{
			Note(FormatString("the material setting \"@\" has no place on the Material Output of the Cycles node space; Blender's default is used.", name)) iferr_return;
			continue;
		}
		JsonTree tree;
		tree.Parse(settings.values[i]) iferr_return;
		PortValue fitted;
		if (!FitProperty(*property, JsonValue { &tree, 0 }, fitted))
		{
			Note(FormatString("@ for the material setting @ is no value the Cycles node space can hold; Blender's default is used.", settings.values[i],
				maxon::String(property->label))) iferr_return;
			continue;
		}
		for (PlannedNode& node : nodes)
		{
			if (node.definition == nodes[output].definition)
			{
				Set(node, property->identifier, fitted) iferr_return;
			}
		}
	}
	return maxon::OK;
}

// What the material asks of the scene with no Attribute node of its own (MaterialExporter::UseAttribute): the shadow catcher
// an Octane Shadow Catcher material asks of what wears it (OBJECT_SHADOW_CATCHER), an object key, a name a translation read
// in another way. An unwired Attribute node of that name asks the same of the scene (the reader tells the scene export of
// every Attribute node, wired or not); for a name read with announce, one named cr_has_<name> (the reader announces it).
maxon::Result<void> GraphPlan::Reads()
{
	iferr_scope;
	const CyclesNode* const attribute = FindCyclesNodeByType("ShaderNodeAttribute"_s);
	if (!attribute)
		return maxon::OK;
	maxon::BaseArray<maxon::String> named;
	for (const PlannedNode& node : nodes)
	{
		if (node.definition == attribute)
		{
			named.Append(node.attribute) iferr_return;
		}
	}
	maxon::BaseArray<maxon::String> wanted;
	for (const maxon::String& read : _translated.reads)
	{
		if (!named.Contains(read) && !named.Contains("cr_has_"_s + read))
		{
			wanted.Append(read) iferr_return;
		}
	}
	for (const maxon::String& announced : _translated.announced)
	{
		if (!named.Contains("cr_has_"_s + announced))
		{
			wanted.Append("cr_has_"_s + announced) iferr_return;
		}
	}
	for (const maxon::String& name : wanted)
	{
		PlannedNode node;
		node.definition = attribute;
		node.attribute = name;
		node.name = name == maxon::String(OBJECT_SHADOW_CATCHER) ? "Shadow catcher"_s : maxon::String();
		node.comment = name == maxon::String(OBJECT_SHADOW_CATCHER) ? "What wears this material is a shadow catcher"_s : "Asks the scene for this attribute"_s;
		PortValue value;
		value.text = name;
		Set(node, "attribute_name", value) iferr_return;
		PortValue type;
		type.text = "OBJECT"_s;
		Set(node, "attribute_type", type) iferr_return;
		nodes.Append(std::move(node)) iferr_return;
	}
	return maxon::OK;
}

// ---- Structured values -----------------------------------------------------------------------------------------------

maxon::Result<maxon::Url> MakeImageUrl(const cinema::BaseDocument* doc, const maxon::String& path)
{
	iferr_scope;
	const cinema::Filename folder = doc ? doc->GetDocumentPath() : cinema::Filename();
	maxon::String file = path;
	file.Replace("\\"_s, "/"_s) iferr_return;
	if (folder.IsPopulated())
	{
		maxon::String prefix = folder.GetString();
		prefix.Replace("\\"_s, "/"_s) iferr_return;
		if (!prefix.EndsWith("/"_s))
			prefix += "/"_s;
		if (file.ToLower().StartsWith(prefix.ToLower()))
		{
			maxon::Url relative(file.GetPart(prefix.GetLength(), file.GetLength() - prefix.GetLength()));
			if (relative.GetScheme() != maxon::URLSCHEME_RELATIVE)
			{
				relative.SetScheme(maxon::URLSCHEME_RELATIVE) iferr_return;
			}
			return relative;
		}
	}
	return cinema::MaxonConvert(cinema::Filename(path), cinema::MAXONCONVERTMODE::NONE);
}

maxon::String KeptFileName(const maxon::String& material, const maxon::String& imageId, const maxon::String& path)
{
	maxon::String plain;
	for (maxon::Int i = 0; i < material.GetLength(); ++i)
	{
		const maxon::Utf32Char c = material[i];
		const maxon::Bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
		plain += ok ? material.GetPart(i, 1) : "_"_s;
	}
	const maxon::String hex = imageId.GetLength() > 8 ? imageId.GetPart(imageId.GetLength() - 8, 8) : imageId;
	const maxon::String suffix = cinema::Filename(path).GetSuffix();
	return FormatString("@_@.@", plain, hex, suffix.IsPopulated() ? suffix : "exr"_s);
}

// The file as the node names it (MakeImageUrl).
maxon::Result<maxon::Url> GraphPlan::ImageUrl(const maxon::String& path) const
{
	return MakeImageUrl(_exporter.GetDocument(), path);
}

// The source of the node's picture, and the settings of one that plays, where the node has them.
maxon::Result<void> GraphPlan::Sequence(PlannedNode& node, const ImageSequence& sequence)
{
	iferr_scope;
	if (sequence.IsSingle())
		return maxon::OK;
	if (sequence.timing.IsPopulated())
		return Note(FormatString("the @ node plays its files in a way the node cannot say (ping-pong, a range of time or a frame rate of its own); it names the one file.", NodeName(node)));
	PortValue source;
	source.text = sequence.source == IMAGESOURCE::TILED ? "TILED"_s : sequence.source == IMAGESOURCE::MOVIE ? "MOVIE"_s : "SEQUENCE"_s;
	Set(node, "image:source", source) iferr_return;
	if (!sequence.Plays())
		return maxon::OK;
	const struct
	{
		const maxon::Char* name;
		maxon::Float64 value;
	} settings[] = { { "image:frames", maxon::Float64(sequence.frames) }, { "image:start", maxon::Float64(sequence.start) }, { "image:offset", maxon::Float64(sequence.offset) },
		{ "image:cyclic", sequence.cyclic ? 1.0 : 0.0 }, { "image:refresh", sequence.refresh ? 1.0 : 0.0 } };
	for (const auto& setting : settings)
	{
		PortValue number;
		number.number = setting.value;
		Set(node, setting.name, number) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> GraphPlan::Image(PlannedNode& node, const JsonValue& value)
{
	iferr_scope;
	const maxon::String id = value.Text();
	const ImageInfo* const image = _exporter.FindImage(id);
	if (!image || !FindProperty(*node.definition, "image"_s))
		return Note(FormatString("the image of the @ node is not known to the conversion; the node names no file.", NodeName(node)));

	PortValue file;
	maxon::String path = image->path;
	if (image->origin == ImageInfo::ORIGIN::ASSET)
	{
		// A file of the Asset Browser: its URL, which the reader copies out again by itself.
		file.url = image->source;
	}
	else
	{
		if (image->origin == ImageInfo::ORIGIN::BAKED || image->origin == ImageInfo::ORIGIN::PIXELS)
		{
			// A file of this session: to the keeper, which answers where it lasts. Once per picture, which several nodes can
			// show (a baked bump is three Image Texture nodes of one).
			maxon::String kept;
			for (const KeptFile& known : _report.kept)
			{
				if (known.image == id)
					kept = known.path;
			}
			const maxon::Bool again = kept.IsPopulated();
			if (_options.keeper && !again)
			{
				const maxon::String suggested = KeptFileName(_translated.name, id, image->path);
				kept = _options.keeper->Keep(*image, suggested) iferr_return;
			}
			if (kept.IsPopulated())
			{
				path = kept;
				if (!again)
				{
					++_report.files;
					KeptFile copy;
					copy.image = id;
					copy.path = kept;
					_report.kept.Append(std::move(copy)) iferr_return;
				}
			}
			else
			{
				Note(FormatString("the picture \"@\" is a file of this session, deleted when the document is closed; the converted material names it all the same.",
					cinema::Filename(image->path).GetFileString())) iferr_return;
			}
			if (image->origin == ImageInfo::ORIGIN::BAKED)
				node.comment = image->what.IsPopulated() ? FormatString("Baked into a picture at conversion: @", image->what) : "Baked into a picture at conversion"_s;
			else
				node.comment = "Computed into a picture at conversion"_s;
		}
		file.url = ImageUrl(path) iferr_return;
	}
	Set(node, "image", file) iferr_return;
	Sequence(node, image->sequence) iferr_return;

	// The colour space: "Non-Color" is DATA; "Color" stands for what the reader chooses for this file and the document
	// (MaterialExporter::GetFileColorSpace), where that is the space the image is read in; any other space by its name
	// (the option labelled with Blender's name).
	const CyclesProperty* const space = FindProperty(*node.definition, "image.colorspace"_s);
	if (!space)
		return maxon::OK;
	PortValue option;
	const maxon::Char* const asColor = _exporter.GetFileColorSpace(path);
	if (image->colorspace == "Non-Color"_s)
		option.text = "DATA"_s;
	else if (asColor && image->colorspace == maxon::String(asColor))
		option.text = "COLOR"_s;
	else
		option.text = OptionLabelled(*space, image->colorspace);
	if (option.text.IsEmpty())
	{
		option.text = "COLOR"_s;
		Note(FormatString("the @ node reads \"@\" in the colour space \"@\", which the node cannot name; it is read as Color.", NodeName(node),
			cinema::Filename(image->path).GetFileString(), image->colorspace)) iferr_return;
	}
	return Set(node, "image.colorspace", option);
}

// A Color Ramp's stops: "ramp:stops" says how many count, each has a position, colour and alpha.
maxon::Result<void> GraphPlan::Ramp(PlannedNode& node, const JsonValue& value)
{
	iferr_scope;
	const JsonValue elements = value.Member("elements"_s);
	if (!value.IsObject() || !FindProperty(*node.definition, "ramp:stops"_s))
		return Note(FormatString("the colour ramp of the @ node has no place in the Cycles node space; it keeps its default.", NodeName(node)));
	struct Stop
	{
		maxon::Float64 values[5] = { 0.0, 0.0, 0.0, 0.0, 1.0 };   // position, r, g, b, alpha
	};
	maxon::BaseArray<Stop> stops;
	for (maxon::Int e = 0; elements.IsList() && e < elements.Count(); ++e)
	{
		const JsonValue element = elements.Item(e);
		if (!element.IsList() || element.Count() < 4)
			continue;
		Stop stop;
		for (maxon::Int i = 0; i < maxon::Min(element.Count(), maxon::Int(5)); ++i)
			stop.values[i] = element.Item(i).Number();
		stops.Append(stop) iferr_return;
	}
	if (stops.IsEmpty())
		return Note(FormatString("the colour ramp of the @ node has no stops; it keeps its default.", NodeName(node)));
	// In rising order of position, stops at one position in their order (as the reader sorts them).
	for (maxon::Int i = 1; i < stops.GetCount(); ++i)
	{
		for (maxon::Int k = i; k > 0 && stops[k].values[0] < stops[k - 1].values[0]; --k)
			std::swap(stops[k], stops[k - 1]);
	}
	maxon::Int most = 0;
	while (FindProperty(*node.definition, FormatString("ramp:position_@", most + 1)))
		++most;
	if (stops.GetCount() == 1)
	{
		// The node counts from two stops: the one stop twice gives the same gradient.
		const Stop one = stops[0];
		stops.Append(one) iferr_return;
	}
	if (stops.GetCount() > most && most >= 2)
	{
		// More than the node holds (Blender's own limit is 32, and so is the node's): every n-th, the ends kept.
		Note(FormatString("the colour ramp of the @ node has @ stops; the Cycles node holds @, so it keeps every few of them.", NodeName(node), stops.GetCount(), most)) iferr_return;
		maxon::BaseArray<Stop> kept;
		for (maxon::Int i = 0; i < most; ++i)
		{
			kept.Append(stops[i * (stops.GetCount() - 1) / (most - 1)]) iferr_return;
		}
		stops = std::move(kept);
	}
	PortValue interpolation;
	interpolation.text = value.Member("interpolation"_s).Text();
	const CyclesProperty* const interpolationProperty = FindProperty(*node.definition, "ramp:interpolation"_s);
	if (interpolation.text.IsPopulated() && interpolationProperty && HasOption(*interpolationProperty, interpolation.text))
	{
		Set(node, "ramp:interpolation", interpolation) iferr_return;
	}
	else if (interpolation.text.IsPopulated())
	{
		Note(FormatString("\"@\" for the interpolation of the @ node's colour ramp is no option of the Cycles node; its default is used.", interpolation.text, NodeName(node))) iferr_return;
	}
	PortValue count;
	count.text = FormatString("s@", stops.GetCount());
	Set(node, "ramp:stops", count) iferr_return;
	for (maxon::Int i = 0; i < stops.GetCount(); ++i)
	{
		PortValue position;
		position.number = stops[i].values[0];
		PortValue color;
		color.vector = maxon::Vector(stops[i].values[1], stops[i].values[2], stops[i].values[3]);
		PortValue alpha;
		alpha.number = stops[i].values[4];
		const CyclesProperty* const p = FindProperty(*node.definition, FormatString("ramp:position_@", i + 1));
		const CyclesProperty* const c = FindProperty(*node.definition, FormatString("ramp:color_@", i + 1));
		const CyclesProperty* const a = FindProperty(*node.definition, FormatString("ramp:alpha_@", i + 1));
		if (p)
		{
			Set(node, p->identifier, position) iferr_return;
		}
		if (c)
		{
			Set(node, c->identifier, color) iferr_return;
		}
		if (a)
		{
			Set(node, a->identifier, alpha) iferr_return;
		}
	}
	return maxon::OK;
}

// The curves of a curve node: each curve's points joined by straight lines (the reader samples the spline
// and sends the points again), in the control's square, whose range is widened to the points (the reader widens the
// clipping rectangle to them too).
maxon::Result<void> GraphPlan::Curves(PlannedNode& node, const JsonValue& value)
{
	iferr_scope;
	if (!value.IsObject())
		return Note(FormatString("the curves of the @ node have no place in the Cycles node space; they keep their defaults.", NodeName(node)));
	PortValue extend;
	extend.text = value.Member("extend"_s).Text();
	const CyclesProperty* const extendProperty = FindProperty(*node.definition, "curve:extend"_s);
	if (extend.text.IsPopulated() && extendProperty && HasOption(*extendProperty, extend.text))
	{
		Set(node, "curve:extend", extend) iferr_return;
	}
	const JsonValue curves = value.Member("curves"_s);
	for (maxon::Int index = 0; curves.IsList() && index < curves.Count(); ++index)
	{
		const JsonValue points = curves.Item(index);
		if (!points.IsList())
			continue;   // null: that curve stays as Blender has it, as the node's own does
		const CyclesProperty* const property = FindProperty(*node.definition, FormatString("curve:@", index));
		if (!property || property->kind != 'k')
		{
			Note(FormatString("curve @ of the @ node has no place in the Cycles node space; it is left out.", index, NodeName(node))) iferr_return;
			continue;
		}
		maxon::Vector2d areaMin;
		maxon::Vector2d areaMax;
		GetCyclesCurveArea(*property, areaMin, areaMax);
		const maxon::Vector2d size = areaMax - areaMin;
		maxon::BaseArray<maxon::Vector2d> knots;
		maxon::Bool rounded = false;
		for (maxon::Int p = 0; p < points.Count(); ++p)
		{
			const JsonValue point = points.Item(p);
			if (!point.IsList() || point.Count() < 2 || !point.Item(0).IsNumber() || !point.Item(1).IsNumber())
				continue;
			const maxon::String handle = point.Count() > 2 ? point.Item(2).Text() : "AUTO"_s;
			rounded = rounded || handle != "VECTOR"_s;
			knots.Append(maxon::Vector2d((point.Item(0).Number() - areaMin.x) / size.x, (point.Item(1).Number() - areaMin.y) / size.y)) iferr_return;
		}
		// (Two rounded points are a straight line in Blender too: a curve nobody touched.)
		if (rounded && knots.GetCount() > 2)
		{
			Note(FormatString("curve @ of the @ node has rounded points, which the conversion writes as points joined by straight lines.",
				maxon::String(property->label), NodeName(node))) iferr_return;
		}
		maxon::Vector2d low(0.0, 0.0);
		maxon::Vector2d high(1.0, 1.0);
		for (const maxon::Vector2d& knot : knots)
		{
			low = maxon::Vector2d(maxon::Min(low.x, knot.x), maxon::Min(low.y, knot.y));
			high = maxon::Vector2d(maxon::Max(high.x, knot.x), maxon::Max(high.y, knot.y));
		}
		// The spline is flat outside its first and last knot, where Blender goes on in the slope of the curve's ends unless its
		// "extend" says otherwise.
		if (knots.GetCount() >= 2 && (extend.text.IsEmpty() || extend.text == "EXTRAPOLATED"_s))
		{
			maxon::Int first = 0;
			maxon::Int last = 0;
			for (maxon::Int k = 1; k < knots.GetCount(); ++k)
			{
				if (knots[k].x < knots[first].x)
					first = k;
				if (knots[k].x > knots[last].x)
					last = k;
			}
			if (knots[first].x > low.x + 1.0e-4 || knots[last].x < high.x - 1.0e-4)
			{
				Note(FormatString("curve @ of the @ node ends inside its area; beyond its first and last point it is flat, where Blender goes on in the curve's slope.",
					maxon::String(property->label), NodeName(node))) iferr_return;
			}
		}
		PortValue curve;
		curve.spline = maxon::SplineMapper::Create() iferr_return;
		curve.spline.SetRange(low, high) iferr_return;
		for (maxon::Int k = 0; k < knots.GetCount(); ++k)
		{
			maxon::SplineMapperKnot knot;
			knot.position = knots[k];
			knot.interpolation = maxon::SPLINEMAPPER_KNOT_INTERPOLATION_TYPE::LINEAR;
			// The knot's id in the upper 16 bits (SPLINEMAPPER_KNOT_SET_ID, which compiles only inside namespace maxon).
			knot.flags = maxon::SPLINEMAPPER_KNOT_FLAGS((k + 1) << 16);
			curve.spline.InsertKnot(k, knot) iferr_return;
		}
		Set(node, property->identifier, curve) iferr_return;
	}
	return maxon::OK;
}

// ---- The material ----------------------------------------------------------------------------------------------------

static maxon::Result<void> SetPort(const maxon::GraphNode& port, const PortValue& value, ColorStore* colors)
{
	iferr_scope;
	switch (value.kind)
	{
		case 'e':
		{
			maxon::Id option;
			option.Init(value.text) iferr_return;
			port.SetPortValue(option) iferr_return;
			break;
		}
		case 'b': port.SetPortValue(maxon::Bool(value.number != 0.0)) iferr_return; break;
		case 'i': port.SetPortValue(maxon::Int(value.number)) iferr_return; break;
		case 'f': port.SetPortValue(maxon::Float(value.number)) iferr_return; break;
		case 'c':
		{
			const cinema::Vector color = colors ? colors->Store(value.vector) : cinema::Vector(value.vector);
			port.SetPortValue(maxon::Color(color.x, color.y, color.z)) iferr_return;
			break;
		}
		case 'v': port.SetPortValue(maxon::Vector(value.vector)) iferr_return; break;
		case 't': port.SetPortValue(value.text) iferr_return; break;
		case 'u': port.SetPortValue(value.url) iferr_return; break;
		case 'k': port.SetPortValue(value.spline) iferr_return; break;
		default: break;
	}
	return maxon::OK;
}

static maxon::Result<maxon::Id> MakeId(const maxon::String& text)
{
	iferr_scope;
	maxon::Id id;
	id.Init(text) iferr_return;
	return id;
}

// The places of the nodes (node_place.h, PlaceNodesInColumns): the heights from the sockets the node shows.
static maxon::Result<void> PlaceNodes(maxon::BaseArray<PlannedNode>& nodes, const maxon::BaseArray<PlannedWire>& wires, maxon::Int output)
{
	iferr_scope;
	maxon::BaseArray<ColumnNode> columns;
	for (const PlannedNode& node : nodes)
	{
		ColumnNode column;
		column.node = node.made;
		if (node.definition && node.made.IsValid())
		{
			maxon::Int shown = 0;
			for (maxon::Int s = 0; s < node.definition->inputCount; ++s)
			{
				const maxon::Bool on = IsCyclesSocketShown(node.made, *node.definition, node.definition->inputs[s]) iferr_return;
				shown += on ? 1 : 0;
			}
			for (maxon::Int s = 0; s < node.definition->outputCount; ++s)
			{
				const maxon::Bool on = IsCyclesSocketShown(node.made, *node.definition, node.definition->outputs[s]) iferr_return;
				shown += on ? 1 : 0;
			}
			column.height = NODE_PLACE_HEADER + NODE_PLACE_PORT * maxon::Float(shown);
		}
		columns.Append(std::move(column)) iferr_return;
	}
	maxon::BaseArray<ColumnWire> columnWires;
	for (const PlannedWire& wire : wires)
	{
		ColumnWire column;
		column.from = wire.from;
		column.to = wire.to;
		column.toRow = wire.toSocket;
		columnWires.Append(column) iferr_return;
	}
	return PlaceNodesInColumns(columns, columnWires, output);
}

// Makes the material of @p plan. The caller frees it on an error.
static maxon::Result<void> BuildMaterial(cinema::BaseMaterial* material, GraphPlan& plan, const CyclesGraphOptions& options, ConvertReport& report)
{
	iferr_scope;
	cinema::NodeMaterial* const nodeMaterial = static_cast<cinema::NodeMaterial*>(material);
	const maxon::Id space(CYCLES_NODESPACE_ID);
	nodeMaterial->CreateEmptyGraph(space) iferr_return;
	const maxon::nodes::NodesGraphModelRef model = nodeMaterial->GetGraph(space) iferr_return;
	if (!model)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, "the material has no Cycles graph"_s);
	maxon::GraphTransaction transaction = model.BeginTransaction() iferr_return;
	maxon::Int added = 0;
	if (options.world)
	{
		// The Material Output every material of the space has; it stays unwired (materials/cycles_material.cpp, CreateCyclesWorldMaterial).
		const CyclesNode* const materialOutput = FindCyclesNodeByType("ShaderNodeOutputMaterial"_s);
		if (materialOutput)
		{
			const maxon::Id outputId = MakeId("output"_s) iferr_return;
			model.AddChild(outputId, maxon::Id(materialOutput->asset)) iferr_return;
		}
	}
	for (PlannedNode& node : plan.nodes)
	{
		if (!node.definition)
			continue;
		// The node's index in the NodeGraph as its id ("n3"); a node added for a read "read<n>".
		const maxon::Id id = MakeId(node.index != NOTOK ? FormatString("n@", node.index) : FormatString("read@", added)) iferr_return;
		++added;
		node.made = model.AddChild(id, maxon::Id(node.definition->asset)) iferr_return;
		const maxon::GraphNode inputs = node.made.GetInputs() iferr_return;
		for (const PlannedValue& value : node.values)
		{
			const maxon::GraphNode port = inputs.FindChild(maxon::Id(value.port)) iferr_return;
			if (!port.IsValid())
				return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, FormatString("the @ node has no port @", maxon::String(node.definition->label), maxon::String(value.port)));
			SetPort(port, value.value, options.colors) iferr_return;
		}
		if (node.name.IsPopulated())
		{
			node.made.SetValue(maxon::NODE::BASE::NAME, node.name) iferr_return;
		}
		if (node.comment.IsPopulated())
		{
			node.made.SetValue(maxon::NODE::BASE::COMMENT, node.comment) iferr_return;
			node.made.SetValue(maxon::NODE::BASE::DISPLAYCOMMENT, true) iferr_return;
		}
		++report.nodes;
	}
	for (const PlannedWire& wire : plan.wires)
	{
		const maxon::GraphNode outputs = plan.nodes[wire.from].made.GetOutputs() iferr_return;
		const maxon::GraphNode from = outputs.FindChild(maxon::Id(wire.fromPort)) iferr_return;
		const maxon::GraphNode inputs = plan.nodes[wire.to].made.GetInputs() iferr_return;
		const maxon::GraphNode to = inputs.FindChild(maxon::Id(wire.toPort)) iferr_return;
		if (!from.IsValid() || !to.IsValid())
			return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, FormatString("a port of a wire is missing (@ or @)", maxon::String(wire.fromPort), maxon::String(wire.toPort)));
		from.Connect(to) iferr_return;
		++report.wires;
	}
	if (options.places)
	{
		PlaceNodes(plan.nodes, plan.wires, plan.output) iferr_return;
	}
	transaction.Commit() iferr_return;
	return maxon::OK;
}

maxon::Result<cinema::BaseMaterial*> WriteCyclesMaterial(MaterialExporter& exporter, const TranslatedMaterial& translated,
	const CyclesGraphOptions& options, ConvertReport& report)
{
	iferr_scope;
	GraphPlan plan(exporter, translated, options, report);
	plan.Make() iferr_return;

	// Refused before it exists: a material whose output gets nothing (its surface had no place in the node space).
	maxon::Bool wired = false;
	for (const PlannedWire& wire : plan.wires)
		wired = wired || wire.to == plan.output;
	if (plan.output == NOTOK || !wired)
	{
		report.empty = true;
		const maxon::String line = FormatString("Material \"@\": nothing of it would reach the @; it is not converted.", translated.name,
			options.world ? "World Output"_s : "Material Output"_s);
		report.lines.Append(line) iferr_return;
		return nullptr;
	}

	cinema::BaseMaterial* material = cinema::BaseMaterial::Alloc(Mmaterial);
	if (!material)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	finally
	{
		cinema::BaseMaterial::Free(material);   // on an error: a half-written material never reaches a document
	};
	material->SetName(translated.name);
	BuildMaterial(material, plan, options, report) iferr_return;
	cinema::BaseMaterial* const made = material;
	material = nullptr;
	return made;
}

} // namespace cyclesrender
