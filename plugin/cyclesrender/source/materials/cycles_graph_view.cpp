// SPDX-License-Identifier: Apache-2.0
// A material of Cycles nodes as the converting writers read it (cycles_graph_view.h). Reading order: Init (each node's JSON
// parsed once, the wires sorted by input), the typed getters, then the placement of an image (ReadUvPlacement).

#include "c4d.h"

#include "cycles_graph_view.h"

namespace cyclesrender
{

// ---- The view --------------------------------------------------------------------------------------------------------

maxon::Result<void> CyclesGraphView::Init(MaterialExporter& exporter, const TranslatedMaterial& translated)
{
	iferr_scope;
	_exporter = &exporter;
	_translated = &translated;
	_nodes.Reset();
	const NodeGraph& graph = translated.graph;
	for (maxon::Int i = 0; i < graph.GetNodeCount(); ++i)
	{
		NodeData data;
		if (graph.GetNodeGroup(i).IsEmpty())
			data.definition = FindCyclesNodeByType(graph.GetNodeType(i));
		data.properties.Parse(graph.GetNodeJson(i, NodeGraph::PART::PROPERTIES)) iferr_return;
		data.inputs.Parse(graph.GetNodeJson(i, NodeGraph::PART::INPUTS)) iferr_return;
		data.outputs.Parse(graph.GetNodeJson(i, NodeGraph::PART::OUTPUTS)) iferr_return;
		if (data.definition)
		{
			data.wires.Resize(data.definition->inputCount) iferr_return;
		}
		_nodes.Append(std::move(data)) iferr_return;
		if (output == NOTOK && graph.GetNodeType(i) == "ShaderNodeOutputMaterial"_s)
			output = i;
	}
	// The wires by input; a second wire into one input replaces the first, as Blender's links.new does.
	for (maxon::Int i = 0; i < graph.GetLinkCount(); ++i)
	{
		const NodeGraph::Connection& link = graph.GetLink(i);
		if (link.toNode < 0 || link.toNode >= _nodes.GetCount() || !_nodes[link.toNode].definition)
			continue;
		const maxon::Int index = link.toSocketIndex != NOTOK ? link.toSocketIndex : InputIndex(link.toNode, link.toSocket);
		if (index < 0 || index >= _nodes[link.toNode].wires.GetCount())
			continue;
		_nodes[link.toNode].wires[index] = link.from;
	}
	if (output != NOTOK)
	{
		surface = GetWire(output, "Surface");
		volume = GetWire(output, "Volume");
		displacement = GetWire(output, "Displacement");
	}
	return maxon::OK;
}

maxon::String CyclesGraphView::NodeName(maxon::Int node) const
{
	const maxon::String& label = GetLabel(node);
	if (label.IsPopulated())
		return label;
	const CyclesNode* const definition = GetDefinition(node);
	return definition ? maxon::String(definition->label) : GetType(node);
}

maxon::String CyclesGraphView::Words(maxon::Int node) const
{
	const CyclesNode* const definition = GetDefinition(node);
	const maxon::String kind = definition ? maxon::String(definition->label) : GetType(node);
	const maxon::String& label = GetLabel(node);
	return label.IsPopulated() && label != kind ? FormatString("the @ node \"@\"", kind, label) : FormatString("the @ node", kind);
}

maxon::Bool IsGlassShadowMix(const CyclesGraphView& view, maxon::Int mix)
{
	const NodeOutput factor = view.GetWire(mix, "Fac");
	const NodeOutput second = view.GetWireAt(mix, 2);
	if (!factor.IsValid() || !second.IsValid() || !view.Is(second.node, "ShaderNodeBsdfTransparent") || !view.Is(factor.node, "ShaderNodeMath"))
		return false;
	if (view.GetOption(factor.node, "operation") != "MAXIMUM"_s)
		return false;
	const NodeOutput a = view.GetWire(factor.node, "Value");
	const NodeOutput b = view.GetWire(factor.node, "Value_001");
	if (!a.IsValid() || !b.IsValid() || !view.Is(a.node, "ShaderNodeLightPath") || !view.Is(b.node, "ShaderNodeLightPath"))
		return false;
	return (a.socket == "Is Shadow Ray"_s && b.socket == "Is Diffuse Ray"_s) || (a.socket == "Is Diffuse Ray"_s && b.socket == "Is Shadow Ray"_s);
}

maxon::Bool IsClearTransparent(const CyclesGraphView& view, const NodeOutput& shader)
{
	if (!shader.IsValid() || !view.Is(shader.node, "ShaderNodeBsdfTransparent") || view.GetWire(shader.node, "Color").IsValid())
		return false;
	const cinema::Vector color = view.GetVector(shader.node, "Color");
	return color.x >= 1.0 && color.y >= 1.0 && color.z >= 1.0;
}

// An input by identifier, else by the name the node shows where exactly one input has it.
maxon::Int CyclesGraphView::InputIndex(maxon::Int node, const maxon::String& name) const
{
	const CyclesNode* const definition = _nodes[node].definition;
	if (!definition)
		return NOTOK;
	for (maxon::Int i = 0; i < definition->inputCount; ++i)
	{
		if (name == maxon::String(definition->inputs[i].identifier))
			return i;
	}
	maxon::Int found = NOTOK;
	for (maxon::Int i = 0; i < definition->inputCount; ++i)
	{
		if (name != maxon::String(definition->inputs[i].label))
			continue;
		if (found != NOTOK)
			return NOTOK;
		found = i;
	}
	return found;
}

NodeOutput CyclesGraphView::GetWire(maxon::Int node, const maxon::Char* input) const
{
	if (node < 0 || node >= _nodes.GetCount())
		return NodeOutput();
	return GetWireAt(node, InputIndex(node, maxon::String(input)));
}

NodeOutput CyclesGraphView::GetWireAt(maxon::Int node, maxon::Int index) const
{
	if (node < 0 || node >= _nodes.GetCount() || index < 0 || index >= _nodes[node].wires.GetCount())
		return NodeOutput();
	return _nodes[node].wires[index];
}

// The member of an object keyed by @p identifier, else by @p label; NOTOK when there is none.
maxon::Int CyclesGraphView::Member(const JsonTree& tree, const maxon::String& identifier, const maxon::Char* label) const
{
	const maxon::Int found = tree.Member(0, identifier);
	if (found != NOTOK || !label)
		return found;
	return tree.Member(0, maxon::String(label));
}

static const CyclesSocket* SocketOf(const CyclesNode* definition, const maxon::String& identifier)
{
	if (!definition)
		return nullptr;
	for (maxon::Int i = 0; i < definition->inputCount; ++i)
	{
		if (identifier == maxon::String(definition->inputs[i].identifier))
			return &definition->inputs[i];
	}
	return nullptr;
}

static const CyclesProperty* PropertyOf(const CyclesNode* definition, const maxon::String& identifier)
{
	if (!definition)
		return nullptr;
	for (maxon::Int i = 0; i < definition->propertyCount; ++i)
	{
		if (identifier == maxon::String(definition->properties[i].identifier))
			return &definition->properties[i];
	}
	return nullptr;
}

maxon::Float64 CyclesGraphView::GetFloat(maxon::Int node, const maxon::Char* input) const
{
	if (node < 0 || node >= _nodes.GetCount())
		return 0.0;
	const NodeData& data = _nodes[node];
	const maxon::String identifier(input);
	const CyclesSocket* const socket = SocketOf(data.definition, identifier);
	const maxon::Int member = Member(data.inputs, identifier, socket ? socket->label : nullptr);
	const JsonTree& tree = data.inputs;
	if (member != NOTOK)
	{
		if (tree.Kind(member) == JsonTree::KIND::NUMBER || tree.Kind(member) == JsonTree::KIND::SWITCH)
			return tree.Number(member);
		if (tree.Kind(member) == JsonTree::KIND::LIST && tree.Count(member) > 0)
		{
			const maxon::Int first = tree.Item(member, 0);
			if (tree.Kind(first) == JsonTree::KIND::NUMBER)
				return tree.Number(first);
		}
	}
	return socket ? socket->value[0] : 0.0;
}

cinema::Vector CyclesGraphView::GetVector(maxon::Int node, const maxon::Char* input) const
{
	if (node < 0 || node >= _nodes.GetCount())
		return cinema::Vector();
	const NodeData& data = _nodes[node];
	const maxon::String identifier(input);
	const CyclesSocket* const socket = SocketOf(data.definition, identifier);
	const maxon::Int member = Member(data.inputs, identifier, socket ? socket->label : nullptr);
	const JsonTree& tree = data.inputs;
	if (member != NOTOK)
	{
		if (tree.Kind(member) == JsonTree::KIND::NUMBER)
			return cinema::Vector(tree.Number(member));
		if (tree.Kind(member) == JsonTree::KIND::LIST)
		{
			cinema::Vector value;
			for (maxon::Int i = 0; i < 3 && i < tree.Count(member); ++i)
				value[i] = tree.Number(tree.Item(member, i));
			return value;
		}
	}
	return socket ? cinema::Vector(socket->value[0], socket->value[1], socket->value[2]) : cinema::Vector();
}

maxon::String CyclesGraphView::GetOption(maxon::Int node, const maxon::Char* property) const
{
	if (node < 0 || node >= _nodes.GetCount())
		return maxon::String();
	const NodeData& data = _nodes[node];
	const maxon::Int member = data.properties.Member(0, maxon::String(property));
	if (member != NOTOK)
	{
		const JsonTree::KIND kind = data.properties.Kind(member);
		if (kind == JsonTree::KIND::TEXT)
			return data.properties.Text(member);
		if (kind == JsonTree::KIND::SWITCH)
			return data.properties.Number(member) != 0.0 ? "true"_s : "false"_s;
		if (kind == JsonTree::KIND::NUMBER)
			return maxon::String::FloatToString(data.properties.Number(member));
	}
	const CyclesProperty* const definition = PropertyOf(data.definition, maxon::String(property));
	if (!definition)
		return maxon::String();
	if (definition->kind == 'b')
		return definition->number != 0.0 ? "true"_s : "false"_s;
	if (definition->kind == 'f' || definition->kind == 'i')
		return maxon::String::FloatToString(definition->number);
	return maxon::String(definition->text);
}

maxon::Bool CyclesGraphView::GetSwitch(maxon::Int node, const maxon::Char* property) const
{
	return GetOption(node, property) == "true"_s;
}

maxon::Float64 CyclesGraphView::GetNumber(maxon::Int node, const maxon::Char* property) const
{
	if (node < 0 || node >= _nodes.GetCount())
		return 0.0;
	const NodeData& data = _nodes[node];
	const maxon::Int member = data.properties.Member(0, maxon::String(property));
	if (member != NOTOK && (data.properties.Kind(member) == JsonTree::KIND::NUMBER || data.properties.Kind(member) == JsonTree::KIND::SWITCH))
		return data.properties.Number(member);
	const CyclesProperty* const definition = PropertyOf(data.definition, maxon::String(property));
	return definition ? definition->number : 0.0;
}

cinema::Vector CyclesGraphView::GetOutputValue(maxon::Int node, const maxon::Char* output) const
{
	if (node < 0 || node >= _nodes.GetCount())
		return cinema::Vector();
	const NodeData& data = _nodes[node];
	const maxon::Int member = data.outputs.Member(0, maxon::String(output));
	const JsonTree& tree = data.outputs;
	if (member != NOTOK)
	{
		if (tree.Kind(member) == JsonTree::KIND::NUMBER)
			return cinema::Vector(tree.Number(member));
		if (tree.Kind(member) == JsonTree::KIND::LIST)
		{
			cinema::Vector value;
			for (maxon::Int i = 0; i < 3 && i < tree.Count(member); ++i)
				value[i] = tree.Number(tree.Item(member, i));
			return value;
		}
	}
	// The table's default of the value kept on the output ("output:<socket>").
	const CyclesProperty* const definition = PropertyOf(data.definition, "output:"_s + maxon::String(output));
	if (!definition)
		return cinema::Vector();
	if (definition->kind == 'f')
		return cinema::Vector(definition->number);
	return GetCyclesPropertyVector(*definition);
}

const ImageInfo* CyclesGraphView::GetImage(maxon::Int node) const
{
	if (node < 0 || node >= _nodes.GetCount())
		return nullptr;
	const NodeData& data = _nodes[node];
	const maxon::Int member = data.properties.Member(0, "image"_s);
	if (member == NOTOK || data.properties.Kind(member) != JsonTree::KIND::TEXT)
		return nullptr;
	const ImageInfo* const image = _exporter->FindImage(data.properties.Text(member));
	if (image && !image->sequence.IsSingle())
		_exporter->Warn(FormatString("An image sequence, a movie or a set of UDIM tiles is not converted: the one file \"@\" is used.", cinema::Filename(image->path).GetFileString()));
	return image;
}

maxon::Result<void> CyclesGraphView::GetRamp(maxon::Int node, maxon::BaseArray<Stop>& stops, maxon::String& interpolation) const
{
	iferr_scope;
	stops.Reset();
	interpolation = "LINEAR"_s;
	if (node < 0 || node >= _nodes.GetCount())
		return maxon::OK;
	const JsonTree& tree = _nodes[node].properties;
	const maxon::Int ramp = tree.Member(0, "color_ramp"_s);
	if (ramp == NOTOK)
		return maxon::OK;
	const maxon::Int kind = tree.Member(ramp, "interpolation"_s);
	if (kind != NOTOK && tree.Kind(kind) == JsonTree::KIND::TEXT)
		interpolation = tree.Text(kind);
	const maxon::Int elements = tree.Member(ramp, "elements"_s);
	for (maxon::Int e = 0; e < tree.Count(elements); ++e)
	{
		const maxon::Int element = tree.Item(elements, e);
		if (tree.Count(element) < 4)
			continue;
		Stop stop;
		stop.position = tree.Number(tree.Item(element, 0));
		stop.color = cinema::Vector(tree.Number(tree.Item(element, 1)), tree.Number(tree.Item(element, 2)), tree.Number(tree.Item(element, 3)));
		stop.alpha = tree.Count(element) > 4 ? tree.Number(tree.Item(element, 4)) : 1.0;
		stops.Append(stop) iferr_return;
	}
	for (maxon::Int i = 1; i < stops.GetCount(); ++i)
	{
		for (maxon::Int k = i; k > 0 && stops[k].position < stops[k - 1].position; --k)
			std::swap(stops[k], stops[k - 1]);
	}
	return maxon::OK;
}

maxon::Int CyclesGraphView::CountConsumers(const NodeOutput& from) const
{
	maxon::Int count = 0;
	for (const NodeData& data : _nodes)
	{
		for (const NodeOutput& wire : data.wires)
			count += wire.node == from.node && wire.socket == from.socket ? 1 : 0;
	}
	return count;
}

// ---- Where an image is looked up -------------------------------------------------------------------------------------

maxon::Bool UvPlacement::IsIdentity() const
{
	return m[0][0] == 1.0 && m[0][1] == 0.0 && m[1][0] == 0.0 && m[1][1] == 1.0 && t[0] == 0.0 && t[1] == 0.0;
}

// The affine map p -> a p + b applied after @p inner: the result's (m, t).
static void Then(UvPlacement& inner, const maxon::Float64 a[2][2], const maxon::Float64 b[2])
{
	maxon::Float64 m[2][2];
	maxon::Float64 t[2];
	for (maxon::Int r = 0; r < 2; ++r)
	{
		for (maxon::Int c = 0; c < 2; ++c)
			m[r][c] = a[r][0] * inner.m[0][c] + a[r][1] * inner.m[1][c];
		t[r] = a[r][0] * inner.t[0] + a[r][1] * inner.t[1] + b[r];
	}
	for (maxon::Int r = 0; r < 2; ++r)
	{
		for (maxon::Int c = 0; c < 2; ++c)
			inner.m[r][c] = m[r][c];
		inner.t[r] = t[r];
	}
}

static void Unknown(UvPlacement& placement, const maxon::String& problem)
{
	if (placement.known)
		placement.problem = problem;
	placement.known = false;
}

static maxon::Result<void> Walk(const CyclesGraphView& view, const NodeOutput& vector, UvPlacement& placement, maxon::Int depth)
{
	iferr_scope;
	if (!vector.IsValid())
		return maxon::OK;   // nothing wired: the UV map
	const maxon::Int node = vector.node;
	if (depth > 16)
	{
		Unknown(placement, "its coordinates come through too many nodes"_s);
		return maxon::OK;
	}
	const maxon::String name = view.NodeName(node);
	if (view.Is(node, "ShaderNodeTexCoord"))
	{
		if (vector.socket != "UV"_s)
			Unknown(placement, FormatString("it is looked up at the @ output of the Texture Coordinate node", vector.socket));
		return maxon::OK;
	}
	if (view.Is(node, "ShaderNodeUVMap"))
	{
		placement.uvMap = view.GetOption(node, "uv_map");
		return maxon::OK;
	}
	if (view.Is(node, "ShaderNodeMapping"))
	{
		const maxon::String type = view.GetOption(node, "vector_type");
		if (type != "POINT"_s && type != "TEXTURE"_s)
		{
			Unknown(placement, FormatString("the Mapping node \"@\" is of the type @", name, type));
			return maxon::OK;
		}
		for (const maxon::Char* input : { "Location", "Rotation", "Scale" })
		{
			if (view.GetWire(node, input).IsValid())
				Unknown(placement, FormatString("the @ of the Mapping node \"@\" is wired", maxon::String(input), name));
		}
		const NodeOutput inner = view.GetWire(node, "Vector");
		if (!inner.IsValid())
		{
			// Blender maps the coordinates (0, 0, 0) then, one point of the picture.
			Unknown(placement, FormatString("nothing is wired into the Vector of the Mapping node \"@\"", name));
			return maxon::OK;
		}
		Walk(view, inner, placement, depth + 1) iferr_return;
		const cinema::Vector location = view.GetVector(node, "Location");
		const cinema::Vector rotation = view.GetVector(node, "Rotation");
		const cinema::Vector scale = view.GetVector(node, "Scale");
		if (rotation.x != 0.0 || rotation.y != 0.0)
			Unknown(placement, FormatString("the Mapping node \"@\" turns about X or Y", name));
		const maxon::Float64 c = maxon::Cos(rotation.z);
		const maxon::Float64 s = maxon::Sin(rotation.z);
		if (type == "POINT"_s)
		{
			// R (S p) + L
			const maxon::Float64 a[2][2] = { { c * scale.x, -s * scale.y }, { s * scale.x, c * scale.y } };
			const maxon::Float64 b[2] = { location.x, location.y };
			Then(placement, a, b);
		}
		else
		{
			// The inverse: S^-1 R^-1 (p - L)
			if (scale.x == 0.0 || scale.y == 0.0)
			{
				Unknown(placement, FormatString("the Mapping node \"@\" scales by 0", name));
				return maxon::OK;
			}
			const maxon::Float64 a[2][2] = { { c / scale.x, s / scale.x }, { -s / scale.y, c / scale.y } };
			const maxon::Float64 b[2] = { -(a[0][0] * location.x + a[0][1] * location.y), -(a[1][0] * location.x + a[1][1] * location.y) };
			Then(placement, a, b);
		}
		return maxon::OK;
	}
	if (view.Is(node, "ShaderNodeVectorMath"))
	{
		const maxon::String operation = view.GetOption(node, "operation");
		const NodeOutput first = view.GetWire(node, "Vector");
		const NodeOutput second = view.GetWire(node, "Vector_001");
		const NodeOutput third = view.GetWire(node, "Vector_002");
		const NodeOutput scaleWire = view.GetWire(node, "Scale");
		const cinema::Vector b1 = view.GetVector(node, "Vector_001");
		const cinema::Vector b2 = view.GetVector(node, "Vector_002");
		const cinema::Vector a1 = view.GetVector(node, "Vector");
		const maxon::Bool firstOnly = first.IsValid() && !second.IsValid() && !third.IsValid() && !scaleWire.IsValid();
		const maxon::Bool secondOnly = !first.IsValid() && second.IsValid() && !third.IsValid() && !scaleWire.IsValid();
		maxon::Float64 a[2][2] = { { 1.0, 0.0 }, { 0.0, 1.0 } };
		maxon::Float64 b[2] = { 0.0, 0.0 };
		maxon::Bool known = true;
		NodeOutput inner;
		if (operation == "ADD"_s && (firstOnly || secondOnly))
		{
			inner = firstOnly ? first : second;
			const cinema::Vector add = firstOnly ? b1 : a1;
			b[0] = add.x;
			b[1] = add.y;
		}
		else if (operation == "SUBTRACT"_s && firstOnly)
		{
			inner = first;
			b[0] = -b1.x;
			b[1] = -b1.y;
		}
		else if (operation == "SUBTRACT"_s && secondOnly)
		{
			inner = second;
			a[0][0] = a[1][1] = -1.0;
			b[0] = a1.x;
			b[1] = a1.y;
		}
		else if (operation == "MULTIPLY"_s && (firstOnly || secondOnly))
		{
			inner = firstOnly ? first : second;
			const cinema::Vector by = firstOnly ? b1 : a1;
			a[0][0] = by.x;
			a[1][1] = by.y;
		}
		else if (operation == "DIVIDE"_s && firstOnly && b1.x != 0.0 && b1.y != 0.0)
		{
			inner = first;
			a[0][0] = 1.0 / b1.x;
			a[1][1] = 1.0 / b1.y;
		}
		else if (operation == "SCALE"_s && first.IsValid() && !scaleWire.IsValid())
		{
			inner = first;
			a[0][0] = a[1][1] = view.GetFloat(node, "Scale");
		}
		else if (operation == "MULTIPLY_ADD"_s && firstOnly)
		{
			inner = first;
			a[0][0] = b1.x;
			a[1][1] = b1.y;
			b[0] = b2.x;
			b[1] = b2.y;
		}
		else
		{
			known = false;
		}
		if (!known)
		{
			Unknown(placement, FormatString("the Vector Math node \"@\" (@) in front of it is no placement", name, operation));
			return maxon::OK;
		}
		Walk(view, inner, placement, depth + 1) iferr_return;
		Then(placement, a, b);
		return maxon::OK;
	}
	Unknown(placement, FormatString("it is looked up at what the @ node gives", name));
	return maxon::OK;
}

maxon::Result<UvPlacement> ReadUvPlacement(const CyclesGraphView& view, const NodeOutput& vector)
{
	iferr_scope;
	UvPlacement placement;
	Walk(view, vector, placement, 0) iferr_return;
	return placement;
}

} // namespace cyclesrender
