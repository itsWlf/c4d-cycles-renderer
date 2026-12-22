// SPDX-License-Identifier: Apache-2.0
// Redshift's material nodes as Blender shaders (redshift_material.h): the Standard Material, the OpenPBR Material and the old
// Material as Principled BSDFs, Incandescent, Sprite, the Material Blender, the Material Layer and the Ray Switch; and the node at
// the Output's Volume. What each option maps to is listed in docs/reference/c4d-sdk.md, "Redshift Standard Material"; the nodes
// wired into the inputs are translated by redshift_nodes.cpp. One RedshiftNodes object is handed through all of them, so that a
// node that feeds several inputs is translated once.

#include "c4d.h"
#include "c4d_basematerial.h"
#include "maxon/graph.h"
#include "maxon/graph_basics.h"
#include "maxon/nodesgraph.h"
#include "maxon/derived_nodeattributes.h"
#include "maxon/url.h"

#include "../sdk_compat.h"
#include "../scene/coords.h"
#include "cycles_node_material.h"
#include "material_export.h"
#include "redshift_material.h"
#include "redshift_nodes.h"

#define RS_NODE "com.redshift3d.redshift4c4d.nodes.core."

namespace cyclesrender
{

// A colour input: its value, and the output of the texture plugged into it, if any.
struct ColorInput
{
	cinema::Vector value = cinema::Vector(1.0);
	NodeOutput texture;
};

// A number input, likewise.
struct NumberInput
{
	maxon::Float64 value = 0.0;
	NodeOutput texture;
};

class RedshiftReader
{
public:
	RedshiftReader(MaterialExporter& exporter, NodeGraph& graph, const cinema::BaseMaterial* material, RedshiftNodes& nodes, const maxon::GraphNode& inputs)
		: _exporter(exporter), _graph(graph), _material(material), _nodes(nodes), _inputs(inputs) { }

	maxon::Result<maxon::Float64> Number(const maxon::Id& id, maxon::Float64 fallback) const
	{
		iferr_scope;
		const maxon::GraphNode port = _inputs.FindChild(id) iferr_return;
		if (!port.IsValid())
			return fallback;
		iferr (const maxon::Opt<const maxon::Float&> value = port.GetEffectivePortValue<maxon::Float>())
			return fallback;
		return value ? maxon::Float64(*value) : fallback;
	}

	maxon::Result<maxon::Int> Integer(const maxon::Id& id, maxon::Int fallback) const
	{
		iferr_scope;
		const maxon::GraphNode port = _inputs.FindChild(id) iferr_return;
		if (!port.IsValid())
			return fallback;
		iferr (const maxon::Opt<const maxon::Int&> value = port.GetEffectivePortValue<maxon::Int>())
			return fallback;
		return value ? *value : fallback;
	}

	maxon::Result<maxon::Bool> Switch(const maxon::Id& id, maxon::Bool fallback) const
	{
		iferr_scope;
		const maxon::GraphNode port = _inputs.FindChild(id) iferr_return;
		if (!port.IsValid())
			return fallback;
		iferr (const maxon::Opt<const maxon::Bool&> value = port.GetEffectivePortValue<maxon::Bool>())
			return fallback;
		return value ? *value : fallback;
	}

	maxon::Result<cinema::Vector> Color(const maxon::Id& id, const cinema::Vector& fallback) const
	{
		iferr_scope;
		const maxon::GraphNode port = _inputs.FindChild(id) iferr_return;
		return PortColor(port, fallback);
	}

	/// A pair of numbers (a texture's repeats).
	maxon::Result<maxon::Vector2d> Pair(const maxon::Id& id, const maxon::Vector2d& fallback) const
	{
		iferr_scope;
		const maxon::GraphNode port = _inputs.FindChild(id) iferr_return;
		if (!port.IsValid())
			return fallback;
		iferr (const maxon::Opt<const maxon::Vector2d&> value = port.GetEffectivePortValue<maxon::Vector2d>())
			return fallback;
		return value ? *value : fallback;
	}

	/// A colour input with the texture plugged into it. @p what names the input in a warning. @p colorData false: three
	/// numbers (a subsurface radius), a picture read there holds data.
	maxon::Result<ColorInput> ColorWithTexture(const maxon::Id& id, const cinema::Vector& fallback, const maxon::Char* what, maxon::Bool colorData = true)
	{
		iferr_scope;
		ColorInput input;
		const maxon::GraphNode port = _inputs.FindChild(id) iferr_return;
		input.value = PortColor(port, fallback) iferr_return;
		input.texture = Texture(port, colorData, what) iferr_return;
		return input;
	}

	/// Names every input of @p node that has something wired into it and is not in @p read (the ids of the inputs whose
	/// wires the translation follows): one line per input (0.4.0).
	/// @p label names the node ("Standard Material").
	maxon::Result<void> NameOtherWires(const maxon::BaseArray<maxon::Id>& read, const maxon::Char* label) const
	{
		iferr_scope;
		maxon::BaseArray<maxon::GraphNode> ports;
		_inputs.GetChildren([&ports](const maxon::GraphNode& child) -> maxon::Result<maxon::Bool>
			{
				iferr_scope;
				ports.Append(child) iferr_return;
				return true;
			}, maxon::NODE_KIND::INPORT) iferr_return;
		for (const maxon::GraphNode& port : ports)
		{
			const maxon::GraphNode source = RedshiftNodes::SourceNode(port) iferr_return;
			if (!source.IsValid())
				continue;
			const maxon::Id id(port.GetId());
			if (read.Contains(id))
				continue;
			// The port's own name: what follows the node's id ("standardmaterial.refr_abbe").
			maxon::String name = id.ToString();
			const maxon::Int dot = name.FindLastIndex('.');
			if (dot >= 0)
				name = name.GetPart(dot + 1, name.GetLength() - dot - 1);
			const maxon::String kind = RedshiftNodes::ShortName(source) iferr_return;
			Warn(FormatString("the \"@\" node wired into the @'s input \"@\" is not translated; the value set on the input is used.", kind, maxon::String(label), name));
		}
		return maxon::OK;
	}

	/// The same with the ids of the inputs that are followed as a list of names.
	template <maxon::Int COUNT> maxon::Result<void> NameOtherWires(const maxon::Char* const (&read)[COUNT], const maxon::Char* label) const
	{
		iferr_scope;
		maxon::BaseArray<maxon::Id> ids;
		for (const maxon::Char* const name : read)
		{
			ids.Append(maxon::Id(name)) iferr_return;
		}
		return NameOtherWires(ids, label);
	}

	maxon::Result<NumberInput> NumberWithTexture(const maxon::Id& id, maxon::Float64 fallback, const maxon::Char* what)
	{
		iferr_scope;
		NumberInput input;
		input.value = Number(id, fallback) iferr_return;
		const maxon::GraphNode port = _inputs.FindChild(id) iferr_return;
		input.texture = Texture(port, false, what) iferr_return;
		return input;
	}

	/// The normal what is plugged into @p id gives: a Bump Map, the old Normal Map, Round Corners or
	/// a Bump Blender, as Blender's Bump, Normal Map and Bevel nodes.
	maxon::Result<NodeOutput> Bump(const maxon::Id& id, const maxon::Char* what)
	{
		iferr_scope;
		const maxon::GraphNode port = _inputs.FindChild(id) iferr_return;
		const maxon::GraphNode source = RedshiftNodes::SourceNode(port) iferr_return;
		if (!source.IsValid())
			return NodeOutput();
		return BumpOf(source, what, 0);
	}

	maxon::Result<NodeOutput> BumpOf(const maxon::GraphNode& source, const maxon::Char* what, maxon::Int depth)
	{
		iferr_scope;
		const maxon::Id asset = AssetOf(source) iferr_return;
		const maxon::GraphNode inputs = source.GetInputs() iferr_return;
		RedshiftReader node(_exporter, _graph, _material, _nodes, inputs);
		if (depth > 8)
		{
			Warn(FormatString("the bump nodes plugged into @ are nested too deeply; there is no bump.", maxon::String(what)));
			return NodeOutput();
		}
		if (asset == maxon::Id(RS_NODE "bumpmap"))
		{
			const maxon::Bool enabled = node.Switch(maxon::Id(RS_NODE "bumpmap.inuse"), true) iferr_return;
			if (!enabled)
				return NodeOutput();
			const maxon::GraphNode input = inputs.FindChild(maxon::Id(RS_NODE "bumpmap.input")) iferr_return;
			const NodeOutput texture = Texture(input, false, what) iferr_return;
			if (!texture.IsValid())
				return NodeOutput();
			const maxon::Float64 scale = node.Number(maxon::Id(RS_NODE "bumpmap.scale"), 1.0) iferr_return;
			const maxon::Int type = node.Integer(maxon::Id(RS_NODE "bumpmap.inputtype"), 0) iferr_return;
			static const maxon::Char* const FOLLOWED[] = { RS_NODE "bumpmap.input" };
			node.NameOtherWires(FOLLOWED, "Bump Map") iferr_return;
			if (type == 0)
			{
				// (An offset alone bumps nothing: only a range that changes the height's size is named.)
				const maxon::Float64 oldMin = node.Number(maxon::Id(RS_NODE "bumpmap.oldrange_min"), 0.0) iferr_return;
				const maxon::Float64 oldMax = node.Number(maxon::Id(RS_NODE "bumpmap.oldrange_max"), 1.0) iferr_return;
				const maxon::Float64 newMin = node.Number(maxon::Id(RS_NODE "bumpmap.newrange_min"), 0.0) iferr_return;
				const maxon::Float64 newMax = node.Number(maxon::Id(RS_NODE "bumpmap.newrange_max"), 1.0) iferr_return;
				if (maxon::Abs((newMax - newMin) - (oldMax - oldMin)) > 1e-6)
					Warn(FormatString("the Remap ranges of the Bump Map node plugged into @ are not translated; the height is used as it is.", maxon::String(what)));
				// A height field. Redshift's scale is a height in document units, Blender's distance in metres.
				const maxon::Int bump = _graph.Add("ShaderNodeBump") iferr_return;
				_graph.SetInput(bump, "Strength", 1.0);
				_graph.SetInput(bump, "Distance", Coords::FromDocument(_exporter.GetDocument()).Length(scale));
				_graph.Link(texture, bump, "Height") iferr_return;
				return NodeOutput { bump, "Normal"_s };
			}
			const maxon::Bool flip = node.Switch(maxon::Id(RS_NODE "bumpmap.flipy"), false) iferr_return;
			const maxon::Bool unbiased = node.Switch(maxon::Id(RS_NODE "bumpmap.unbiasednormalmap"), false) iferr_return;
			return NormalMap(texture, type == 1, scale, flip, unbiased);
		}
		if (asset == maxon::Id(RS_NODE "normalmap"))
		{
			// The older Normal Map node, with a file of its own (a tangent-space map).
			const maxon::String image = _nodes.FileImage(source, "normalmap"_s, false, what, "Normal Map") iferr_return;
			if (image.IsEmpty())
				return NodeOutput();
			node.NameOtherWires(maxon::BaseArray<maxon::Id>(), "Normal Map") iferr_return;
			const maxon::Vector2d repeats = node.Pair(maxon::Id(RS_NODE "normalmap.repeats"), maxon::Vector2d(1.0)) iferr_return;
			if (repeats != maxon::Vector2d(1.0) || !_exporter.GetCurrentMapping().IsPlain())
				Warn(FormatString("the Normal Map node plugged into @ is read on the object's UV map as it is: its Texture Repeats and the texture tag's placement are not "
					"translated.", maxon::String(what)));
			const maxon::Int texture = _graph.Add("ShaderNodeTexImage") iferr_return;
			_graph.SetProperty(texture, "image", image);
			const maxon::Float64 scale = node.Number(maxon::Id(RS_NODE "normalmap.scale"), 1.0) iferr_return;
			const maxon::Bool flip = node.Switch(maxon::Id(RS_NODE "normalmap.flipy"), false) iferr_return;
			const maxon::Bool unbiased = node.Switch(maxon::Id(RS_NODE "normalmap.unbiasednormalmap"), false) iferr_return;
			return NormalMap(NodeOutput { texture, "Color"_s }, true, scale, flip, unbiased);
		}
		if (asset == maxon::Id(RS_NODE "roundcorners"))
		{
			// Blender's Bevel node (Cycles only; Eevee keeps the plain normal). The radius is in document units.
			const maxon::Float64 radius = node.Number(maxon::Id(RS_NODE "roundcorners.radius"), 0.5) iferr_return;
			const maxon::Int samples = node.Integer(maxon::Id(RS_NODE "roundcorners.numsamples"), 6) iferr_return;
			const maxon::Bool sameObject = node.Switch(maxon::Id(RS_NODE "roundcorners.sameobjectonly"), false) iferr_return;
			node.NameOtherWires(maxon::BaseArray<maxon::Id>(), "Round Corners") iferr_return;
			if (!sameObject)
				Warn(FormatString("a Round Corners node plugged into @ also rounds where other objects meet the surface; Blender's Bevel rounds the object's own edges only.", maxon::String(what)));
			const maxon::Int bevel = _graph.Add("ShaderNodeBevel") iferr_return;
			_graph.SetInput(bevel, "Radius", Coords::FromDocument(_exporter.GetDocument()).Length(radius));
			_graph.SetPropertyJson(bevel, "samples", FormatString("@", maxon::ClampValue(samples, maxon::Int(1), maxon::Int(128))));
			return NodeOutput { bevel, "Normal"_s };
		}
		if (asset == maxon::Id(RS_NODE "bumpblender"))
		{
			// The base normal, then each layer mixed in by its weight (or added to it in additive mode),
			// the result normalised. Redshift blends bump vectors; blending the normals is close for
			// gentle bumps.
			const maxon::Bool additive = node.Switch(maxon::Id(RS_NODE "bumpblender.additive"), false) iferr_return;
			const maxon::Int geometry = _graph.Add("ShaderNodeNewGeometry") iferr_return;
			const NodeOutput plain { geometry, "Normal"_s };
			NodeOutput result = plain;
			const maxon::GraphNode basePort = inputs.FindChild(maxon::Id(RS_NODE "bumpblender.baseinput")) iferr_return;
			const maxon::GraphNode baseSource = RedshiftNodes::SourceNode(basePort) iferr_return;
			if (baseSource.IsValid())
			{
				const NodeOutput base = BumpOf(baseSource, what, depth + 1) iferr_return;
				if (base.IsValid())
					result = base;
			}
			static const maxon::Char* const LAYERS[3][2] = {
				{ RS_NODE "bumpblender.bumpinput0", RS_NODE "bumpblender.bumpweight0" },
				{ RS_NODE "bumpblender.bumpinput1", RS_NODE "bumpblender.bumpweight1" },
				{ RS_NODE "bumpblender.bumpinput2", RS_NODE "bumpblender.bumpweight2" } };
			static const maxon::Char* const FOLLOWED[] = { RS_NODE "bumpblender.baseinput", RS_NODE "bumpblender.bumpinput0", RS_NODE "bumpblender.bumpweight0",
				RS_NODE "bumpblender.bumpinput1", RS_NODE "bumpblender.bumpweight1", RS_NODE "bumpblender.bumpinput2", RS_NODE "bumpblender.bumpweight2" };
			node.NameOtherWires(FOLLOWED, "Bump Blender") iferr_return;
			for (const auto& layer : LAYERS)
			{
				const maxon::GraphNode layerPort = inputs.FindChild(maxon::Id(layer[0])) iferr_return;
				const maxon::GraphNode layerSource = RedshiftNodes::SourceNode(layerPort) iferr_return;
				if (!layerSource.IsValid())
					continue;
				const NumberInput weight = node.NumberWithTexture(maxon::Id(layer[1]), 0.0, "Bump Blender Weight") iferr_return;
				if (weight.value == 0.0 && !weight.texture.IsValid())
					continue;
				const NodeOutput normal = BumpOf(layerSource, what, depth + 1) iferr_return;
				if (!normal.IsValid())
					continue;
				// Additive: result + w (n - plain); otherwise result + w (n - result).
				const maxon::Int difference = _graph.Add("ShaderNodeVectorMath") iferr_return;
				_graph.SetProperty(difference, "operation", "SUBTRACT"_s);
				_graph.Link(normal, difference, "Vector") iferr_return;
				_graph.Link(additive ? plain : result, difference, "Vector_001") iferr_return;
				NodeOutput change { difference, "Vector"_s };
				if (weight.texture.IsValid())
				{
					const maxon::Int scaled = _graph.Add("ShaderNodeVectorMath") iferr_return;
					_graph.SetProperty(scaled, "operation", "SCALE"_s);
					_graph.Link(change, scaled, "Vector") iferr_return;
					_graph.Link(weight.texture, scaled, "Scale") iferr_return;
					change = NodeOutput { scaled, "Vector"_s };
				}
				const maxon::Int mix = _graph.Add("ShaderNodeVectorMath") iferr_return;
				_graph.SetProperty(mix, "operation", "MULTIPLY_ADD"_s);
				_graph.Link(change, mix, "Vector") iferr_return;
				_graph.SetInput(mix, "Vector_001", cinema::Vector(weight.texture.IsValid() ? 1.0 : weight.value));
				_graph.Link(result, mix, "Vector_002") iferr_return;
				const maxon::Int normalised = _graph.Add("ShaderNodeVectorMath") iferr_return;
				_graph.SetProperty(normalised, "operation", "NORMALIZE"_s);
				_graph.Link(NodeOutput { mix, "Vector"_s }, normalised, "Vector") iferr_return;
				result = NodeOutput { normalised, "Vector"_s };
			}
			return result;
		}
		if (asset == maxon::Id(RS_NODE "flakes"))
		{
			// The surface's normal tilted per flake (a look-alike, redshift_lookalikes.cpp).
			return _nodes.FlakesNormal(source, what);
		}
		NotTranslated(source, what);
		return NodeOutput();
	}

	// A normal map's colour as Blender's Normal Map node: tangent or object space, the green channel
	// inverted for "Flip Y", and an unbiased map (components -1..1) moved into Blender's 0..1.
	maxon::Result<NodeOutput> NormalMap(const NodeOutput& color, maxon::Bool tangent, maxon::Float64 strength, maxon::Bool flip, maxon::Bool unbiased)
	{
		iferr_scope;
		NodeOutput value = color;
		if (unbiased)
		{
			const maxon::Int shift = _graph.Add("ShaderNodeVectorMath") iferr_return;
			_graph.SetProperty(shift, "operation", "MULTIPLY_ADD"_s);
			_graph.Link(value, shift, "Vector") iferr_return;
			_graph.SetInput(shift, "Vector_001", cinema::Vector(0.5));
			_graph.SetInput(shift, "Vector_002", cinema::Vector(0.5));
			value = NodeOutput { shift, "Vector"_s };
		}
		if (flip)
		{
			// (r, 1 - g, b)
			const maxon::Int turn = _graph.Add("ShaderNodeVectorMath") iferr_return;
			_graph.SetProperty(turn, "operation", "MULTIPLY_ADD"_s);
			_graph.Link(value, turn, "Vector") iferr_return;
			_graph.SetInput(turn, "Vector_001", cinema::Vector(1.0, -1.0, 1.0));
			_graph.SetInput(turn, "Vector_002", cinema::Vector(0.0, 1.0, 0.0));
			value = NodeOutput { turn, "Vector"_s };
		}
		const maxon::Int node = _graph.Add("ShaderNodeNormalMap") iferr_return;
		_graph.SetProperty(node, "space", tangent ? "TANGENT"_s : "OBJECT"_s);
		_graph.SetInput(node, "Strength", strength);
		_graph.Link(value, node, "Color") iferr_return;
		return NodeOutput { node, "Normal"_s };
	}

	void Warn(const maxon::String& text) const
	{
		_exporter.Warn(FormatString("Material \"@\": @", _material->GetName(), text));
	}

private:
	static maxon::Result<cinema::Vector> PortColor(const maxon::GraphNode& port, const cinema::Vector& fallback)
	{
		if (!port.IsValid())
			return fallback;
		ifnoerr (const maxon::Opt<const maxon::Color&> rgb = port.GetEffectivePortValue<maxon::Color>())
		{
			if (rgb)
				return cinema::Vector(rgb->r, rgb->g, rgb->b);
		}
		ifnoerr (const maxon::Opt<const maxon::ColorA&> rgba = port.GetEffectivePortValue<maxon::ColorA>())
		{
			if (rgba)
				return cinema::Vector(rgba->r, rgba->g, rgba->b);
		}
		return fallback;
	}

	static maxon::Result<maxon::Id> AssetOf(const maxon::GraphNode& node)
	{
		iferr_scope;
		const maxon::IdAndVersion asset = OptOrDefault(node.GetValue<decltype(maxon::nodes::AssetId)>()) iferr_return;
		return asset.Get<0>();
	}

	void NotTranslated(const maxon::GraphNode& node, const maxon::Char* what) const
	{
		maxon::Id asset;
		iferr (asset = AssetOf(node))
			asset = maxon::Id();
		maxon::String name = asset.ToString();
		const maxon::String prefix = maxon::String(RS_NODE);
		if (name.StartsWith(prefix))
			name = name.GetPart(prefix.GetLength(), name.GetLength() - prefix.GetLength());
		Warn(FormatString("the \"@\" node plugged into @ is not translated; the value set on the input is used.", name, maxon::String(what)));
	}

	// What is wired into the port, as Blender nodes (redshift_nodes.h): a Texture node, or a chain
	// of the nodes that have a counterpart; invalid (and named in the console) otherwise.
	maxon::Result<NodeOutput> Texture(const maxon::GraphNode& port, maxon::Bool colorData, const maxon::Char* what)
	{
		return _nodes.Wired(port, colorData, what);
	}

	MaterialExporter& _exporter;
	NodeGraph& _graph;
	const cinema::BaseMaterial* _material;
	RedshiftNodes& _nodes;
	maxon::GraphNode _inputs;
};

static cinema::Vector Lerp(const cinema::Vector& a, const cinema::Vector& b, maxon::Float64 t)
{
	return a + (b - a) * t;
}

// a * (1 - factor) + b * factor, as a constant where both are constants.
static maxon::Result<ColorInput> MixColors(NodeGraph& graph, const ColorInput& a, const ColorInput& b, maxon::Float64 factor)
{
	iferr_scope;
	if (factor <= 0.0)
		return a;
	if (factor >= 1.0)
		return b;
	ColorInput result;
	if (!a.texture.IsValid() && !b.texture.IsValid())
	{
		result.value = Lerp(a.value, b.value, factor);
		return result;
	}
	const maxon::Int mix = graph.Add("ShaderNodeMix") iferr_return;
	graph.SetProperty(mix, "data_type", "RGBA"_s);
	graph.SetProperty(mix, "blend_type", "MIX"_s);
	graph.SetInput(mix, "Factor_Float", factor);
	graph.SetInput(mix, "A_Color", a.value);
	graph.SetInput(mix, "B_Color", b.value);
	if (a.texture.IsValid())
	{
		graph.Link(a.texture, mix, "A_Color") iferr_return;
	}
	if (b.texture.IsValid())
	{
		graph.Link(b.texture, mix, "B_Color") iferr_return;
	}
	result.value = Lerp(a.value, b.value, factor);
	result.texture = NodeOutput { mix, "Result_Color"_s };
	return result;
}

// The colour times a constant colour.
static maxon::Result<ColorInput> Tint(NodeGraph& graph, const ColorInput& color, const cinema::Vector& factor)
{
	iferr_scope;
	ColorInput result;
	result.value = cinema::Vector(color.value.x * factor.x, color.value.y * factor.y, color.value.z * factor.z);
	if (!color.texture.IsValid() || factor == cinema::Vector(1.0))
	{
		result.texture = color.texture;
		return result;
	}
	const maxon::Int mix = graph.Add("ShaderNodeMix") iferr_return;
	graph.SetProperty(mix, "data_type", "RGBA"_s);
	graph.SetProperty(mix, "blend_type", "MULTIPLY"_s);
	graph.SetInput(mix, "Factor_Float", 1.0);
	graph.SetInput(mix, "B_Color", factor);
	graph.Link(color.texture, mix, "A_Color") iferr_return;
	result.texture = NodeOutput { mix, "Result_Color"_s };
	return result;
}

// The colour times another that may be textured (a base weight, the overall tint).
static maxon::Result<ColorInput> Multiply(NodeGraph& graph, const ColorInput& color, const ColorInput& factor)
{
	iferr_scope;
	if (!factor.texture.IsValid())
		return Tint(graph, color, factor.value);
	ColorInput result;
	result.value = cinema::Vector(color.value.x * factor.value.x, color.value.y * factor.value.y, color.value.z * factor.value.z);
	const maxon::Int mix = graph.Add("ShaderNodeMix") iferr_return;
	graph.SetProperty(mix, "data_type", "RGBA"_s);
	graph.SetProperty(mix, "blend_type", "MULTIPLY"_s);
	graph.SetInput(mix, "Factor_Float", 1.0);
	graph.SetInput(mix, "A_Color", color.value);
	if (color.texture.IsValid())
	{
		graph.Link(color.texture, mix, "A_Color") iferr_return;
	}
	graph.Link(factor.texture, mix, "B_Color") iferr_return;
	result.texture = NodeOutput { mix, "Result_Color"_s };
	return result;
}

// MixColors by a factor that may be textured (Blender's Mix keeps it in 0..1).
static maxon::Result<ColorInput> MixColors(NodeGraph& graph, const ColorInput& a, const ColorInput& b, const NumberInput& factor)
{
	iferr_scope;
	if (!factor.texture.IsValid())
		return MixColors(graph, a, b, maxon::Clamp01(factor.value));
	ColorInput result;
	const maxon::Int mix = graph.Add("ShaderNodeMix") iferr_return;
	graph.SetProperty(mix, "data_type", "RGBA"_s);
	graph.SetProperty(mix, "blend_type", "MIX"_s);
	graph.Link(factor.texture, mix, "Factor_Float") iferr_return;
	graph.SetInput(mix, "A_Color", a.value);
	graph.SetInput(mix, "B_Color", b.value);
	if (a.texture.IsValid())
	{
		graph.Link(a.texture, mix, "A_Color") iferr_return;
	}
	if (b.texture.IsValid())
	{
		graph.Link(b.texture, mix, "B_Color") iferr_return;
	}
	result.value = Lerp(a.value, b.value, maxon::Clamp01(factor.value));
	result.texture = NodeOutput { mix, "Result_Color"_s };
	return result;
}

static maxon::Result<void> SetColor(NodeGraph& graph, maxon::Int node, const maxon::Char* socket, const ColorInput& color)
{
	iferr_scope;
	graph.SetInput(node, socket, color.value);
	if (color.texture.IsValid())
	{
		graph.Link(color.texture, node, socket) iferr_return;
	}
	return maxon::OK;
}

// A glossiness as a roughness: 1 - x.
static maxon::Result<void> InvertNumber(NodeGraph& graph, NumberInput& number)
{
	iferr_scope;
	number.value = 1.0 - number.value;
	if (number.texture.IsValid())
	{
		const maxon::Int invert = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(invert, "operation", "SUBTRACT"_s);
		graph.SetInput(invert, "Value", 1.0);
		graph.Link(number.texture, invert, "Value_001") iferr_return;
		number.texture = NodeOutput { invert, "Value"_s };
	}
	return maxon::OK;
}

// The number, times a factor when it is a constant. A texture is linked as it is: scaling one
// needs a Math node, added only where the factor matters.
static maxon::Result<void> SetNumber(NodeGraph& graph, maxon::Int node, const maxon::Char* socket, const NumberInput& number, maxon::Float64 factor = 1.0)
{
	iferr_scope;
	graph.SetInput(node, socket, number.value * factor);
	if (!number.texture.IsValid())
		return maxon::OK;
	if (factor == 1.0)
	{
		graph.Link(number.texture, node, socket) iferr_return;
		return maxon::OK;
	}
	const maxon::Int math = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(math, "operation", "MULTIPLY"_s);
	graph.SetInput(math, "Value_001", factor);
	graph.Link(number.texture, math, "Value") iferr_return;
	graph.Link(NodeOutput { math, "Value"_s }, node, socket) iferr_return;
	return maxon::OK;
}

// The Standard Material's ports, and the OpenPBR Material's in the same roles (nullptr: it has none).
struct SurfacePorts
{
	const maxon::Char* asset;
	const maxon::Char* baseColor; const maxon::Char* baseWeight; const maxon::Char* diffuseRoughness; const maxon::Char* metalness;
	const maxon::Char* reflWeight; const maxon::Char* reflColor; const maxon::Char* reflRoughness; const maxon::Char* reflGlossiness;
	const maxon::Char* reflIor; const maxon::Char* aniso; const maxon::Char* anisoRotation;
	const maxon::Char* refrWeight; const maxon::Char* refrColor; const maxon::Char* refrRoughness; const maxon::Char* refrDepth;
	const maxon::Char* refrAbbe; const maxon::Char* thinWalled;
	const maxon::Char* sssAmount; const maxon::Char* sssColor; const maxon::Char* sssRadius; const maxon::Char* sssScale; const maxon::Char* sssPhase;
	const maxon::Char* sheenWeight; const maxon::Char* sheenColor; const maxon::Char* sheenRoughness;
	const maxon::Char* filmThickness; const maxon::Char* filmIor;
	const maxon::Char* coatWeight; const maxon::Char* coatColor; const maxon::Char* coatRoughness; const maxon::Char* coatIor;
	const maxon::Char* emissionWeight; const maxon::Char* emissionColor;
	const maxon::Char* opacity; const maxon::Char* overall; const maxon::Char* overallOnEmission;
	const maxon::Char* bump; const maxon::Char* coatBump;
	const maxon::Char* fresnelMode;   ///< the old Material's Fresnel type (0.3.0); nullptr for the others
	const maxon::Char* refrGlossiness; const maxon::Char* sheenGlossiness; const maxon::Char* coatGlossiness;   ///< as reflGlossiness, of the other lobes
};

#define SM RS_NODE "standardmaterial."
static const SurfacePorts STANDARD_PORTS =
{
	RS_NODE "standardmaterial",
	SM "base_color", SM "base_color_weight", SM "diffuse_roughness", SM "metalness",
	SM "refl_weight", SM "refl_color", SM "refl_roughness", SM "refl_isglossiness",
	SM "refl_ior", SM "refl_aniso", SM "refl_aniso_rotation",
	SM "refr_weight", SM "refr_color", SM "refr_roughness", SM "ss_depth",
	SM "refr_abbe", SM "refr_thin_walled",
	SM "ms_amount", SM "ms_color", SM "ms_radius", SM "ms_radius_scale", SM "ms_phase",
	SM "sheen_weight", SM "sheen_color", SM "sheen_roughness",
	SM "thinfilm_thickness", SM "thinfilm_ior",
	SM "coat_weight", SM "coat_color", SM "coat_roughness", SM "coat_ior",
	SM "emission_weight", SM "emission_color",
	SM "opacity_color", SM "overall_color", SM "overallaffectsemission",
	SM "bump_input", SM "coat_bump_input",
	nullptr,
	SM "refr_isglossiness", SM "sheen_isglossiness", SM "coat_isglossiness"
};
#undef SM

// OpenPBR: the same lobes under OpenPBR's names. Its subsurface radius is a number and its radius
// scale a colour (the Standard Material's are the other way round); its thin film is in micrometres
// with a weight; its emission a luminance in nits; its opacity a number.
#define OP RS_NODE "openpbrmaterial."
static const SurfacePorts OPENPBR_PORTS =
{
	RS_NODE "openpbrmaterial",
	OP "base_color", OP "base_weight", OP "base_diffuse_roughness", OP "base_metalness",
	OP "specular_weight", OP "specular_color", OP "specular_roughness", nullptr,
	OP "specular_ior", OP "specular_roughness_anisotropy", nullptr,
	OP "transmission_weight", OP "transmission_color", nullptr, OP "transmission_depth",
	OP "transmission_dispersion_abbe_number", OP "geometry_thin_walled",
	OP "subsurface_weight", OP "subsurface_color", OP "subsurface_radius_scale", OP "subsurface_radius", OP "subsurface_scatter_anisotropy",
	OP "fuzz_weight", OP "fuzz_color", OP "fuzz_roughness",
	OP "thin_film_thickness", OP "thin_film_ior",
	OP "coat_weight", OP "coat_color", OP "coat_roughness", OP "coat_ior",
	OP "emission_luminance", OP "emission_color",
	OP "geometry_opacity", nullptr, nullptr,
	OP "geometry_normal", OP "geometry_coat_normal",
	nullptr,
	nullptr, nullptr, nullptr
};
#undef OP

// The old Material (0.3.0): diffuse, one reflection, refraction, multi-SSS, sheen, coat, emission under its own names,
// read as the Standard Material's lobes (its first SSS layer as the subsurface). Its Fresnel type decides what Metalness means.
#define OM RS_NODE "material."
static const SurfacePorts OLD_MATERIAL_PORTS =
{
	RS_NODE "material",
	OM "diffuse_color", OM "diffuse_weight", OM "diffuse_roughness", OM "refl_metalness",
	OM "refl_weight", OM "refl_color", OM "refl_roughness", OM "refl_isglossiness",
	OM "refl_ior", OM "refl_aniso", OM "refl_aniso_rotation",
	OM "refr_weight", OM "refr_color", OM "refr_roughness", nullptr,
	OM "refr_abbe", OM "refr_thin_walled",
	OM "ms_amount", OM "ms_color0", OM "ms_radius0", OM "ms_radius_scale", nullptr,
	OM "sheen_weight", OM "sheen_color", OM "sheen_roughness",
	nullptr, nullptr,
	OM "coat_weight", OM "coat_color", OM "coat_roughness", OM "coat_ior",
	OM "emission_weight", OM "emission_color",
	OM "opacity_color", OM "overall_color", OM "overallaffectsemission",
	OM "bump_input", OM "coat_bump_input",
	OM "refl_fresnel_mode",
	OM "refr_isglossiness", OM "sheen_isglossiness", OM "coat_isglossiness"
};
#undef OM

// An id of the table, or one that names no port when the material has none.
static maxon::Id PortId(const maxon::Char* name)
{
	return maxon::Id(name ? name : RS_NODE "none");
}

static maxon::Result<maxon::Bool> BuildSurfaceNode(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material, RedshiftNodes& nodes,
	const maxon::GraphNode& node, NodeOutput& surface, maxon::Int depth);

// The Standard Material or the OpenPBR Material as Principled BSDFs.
static maxon::Result<maxon::Bool> BuildStandardSurface(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material, RedshiftNodes& nodes,
	const maxon::GraphNode& standard, const SurfacePorts& ports, NodeOutput& surface)
{
	iferr_scope;
	const maxon::Bool openPbr = &ports == &OPENPBR_PORTS;
	const maxon::GraphNode inputs = standard.GetInputs() iferr_return;
	RedshiftReader read(exporter, graph, material, nodes, inputs);

	// --- read
	ColorInput baseColor = read.ColorWithTexture(PortId(ports.baseColor), cinema::Vector(0.5), "Base Color") iferr_return;
	const NumberInput baseWeight = read.NumberWithTexture(PortId(ports.baseWeight), 1.0, "Base Weight") iferr_return;
	const NumberInput diffuseRoughness = read.NumberWithTexture(PortId(ports.diffuseRoughness), 0.0, "Diffuse Roughness") iferr_return;
	NumberInput metalness = read.NumberWithTexture(PortId(ports.metalness), 0.0, "Metalness") iferr_return;
	if (ports.fresnelMode)
	{
		// The old Material: Metalness counts in its Fresnel type "Metalness" (2) only; "IOR" (3, the default) is the Standard
		// Material's; "IOR (Advanced)" (0, an IOR per channel) and "Color + Edge Tint" (1) are read as "IOR".
		const maxon::Int mode = read.Integer(PortId(ports.fresnelMode), 3) iferr_return;
		if (mode != 2)
		{
			metalness.value = 0.0;
			metalness.texture = NodeOutput();
		}
		if (mode == 0 || mode == 1)
		{
			exporter.Warn(FormatString("Material \"@\": the old Material's Fresnel type \"@\" is not translated; its reflection is read with the IOR.", material->GetName(),
				mode == 0 ? "IOR (Advanced)"_s : "Color + Edge Tint"_s));
		}
		const maxon::Float64 translucency = read.Number(maxon::Id(RS_NODE "material.transl_weight"), 0.0) iferr_return;
		const maxon::Float64 layer2 = read.Number(maxon::Id(RS_NODE "material.ms_weight1"), 0.0) iferr_return;
		const maxon::Float64 layer3 = read.Number(maxon::Id(RS_NODE "material.ms_weight2"), 0.0) iferr_return;
		const maxon::Float64 sssAmountOld = read.Number(maxon::Id(RS_NODE "material.ms_amount"), 0.0) iferr_return;
		if (translucency > 0.0)
			exporter.Warn(FormatString("Material \"@\": the old Material's translucency is not translated.", material->GetName()));
		if (sssAmountOld > 0.0 && (layer2 > 0.0 || layer3 > 0.0))
			exporter.Warn(FormatString("Material \"@\": the old Material's second and third subsurface layers are not translated; its first is.", material->GetName()));
	}

	const NumberInput reflWeight = read.NumberWithTexture(PortId(ports.reflWeight), 1.0, "Reflection Weight") iferr_return;
	const ColorInput reflColor = read.ColorWithTexture(PortId(ports.reflColor), cinema::Vector(1.0), "Reflection Color") iferr_return;
	NumberInput reflRoughness = read.NumberWithTexture(PortId(ports.reflRoughness), 0.2, "Reflection Roughness") iferr_return;
	const maxon::Bool reflGlossiness = read.Switch(PortId(ports.reflGlossiness), false) iferr_return;
	// The inputs from here on take what is wired into them too (0.4.0).
	NumberInput ior = read.NumberWithTexture(PortId(ports.reflIor), 1.5, "IOR") iferr_return;
	NumberInput anisotropy = read.NumberWithTexture(PortId(ports.aniso), 0.0, "Anisotropy") iferr_return;
	NumberInput anisotropyRotation = read.NumberWithTexture(PortId(ports.anisoRotation), 0.0, "Anisotropy Rotation") iferr_return;

	const NumberInput refrWeight = read.NumberWithTexture(PortId(ports.refrWeight), 0.0, "Transmission Weight") iferr_return;
	const ColorInput refrColor = read.ColorWithTexture(PortId(ports.refrColor), cinema::Vector(1.0), "Transmission Color") iferr_return;
	maxon::Float64 refrRoughness = read.Number(PortId(ports.refrRoughness), 0.0) iferr_return;
	const maxon::Bool refrGlossiness = read.Switch(PortId(ports.refrGlossiness), false) iferr_return;
	if (refrGlossiness)
		refrRoughness = 1.0 - refrRoughness;
	const maxon::Float64 refrDepth = read.Number(PortId(ports.refrDepth), 0.0) iferr_return;
	maxon::Float64 dispersion = read.Number(PortId(ports.refrAbbe), 0.0) iferr_return;
	const maxon::Bool thinWalled = read.Switch(PortId(ports.thinWalled), false) iferr_return;

	NumberInput sssAmount = read.NumberWithTexture(PortId(ports.sssAmount), 0.0, "Subsurface Weight") iferr_return;
	const ColorInput sssColor = read.ColorWithTexture(PortId(ports.sssColor), cinema::Vector(1.0), "Subsurface Color") iferr_return;
	const ColorInput sssRadius = read.ColorWithTexture(PortId(ports.sssRadius), cinema::Vector(1.0), "Subsurface Radius", false) iferr_return;
	const NumberInput sssScale = read.NumberWithTexture(PortId(ports.sssScale), 1.0, "Subsurface Scale") iferr_return;
	NumberInput sssPhase = read.NumberWithTexture(PortId(ports.sssPhase), 0.0, "Subsurface Anisotropy") iferr_return;

	const NumberInput sheenWeight = read.NumberWithTexture(PortId(ports.sheenWeight), 0.0, "Sheen Weight") iferr_return;
	const ColorInput sheenColor = read.ColorWithTexture(PortId(ports.sheenColor), cinema::Vector(1.0), "Sheen Color") iferr_return;
	NumberInput sheenRoughness = read.NumberWithTexture(PortId(ports.sheenRoughness), 0.3, "Sheen Roughness") iferr_return;
	const maxon::Bool sheenGlossiness = read.Switch(PortId(ports.sheenGlossiness), false) iferr_return;

	NumberInput filmThickness = read.NumberWithTexture(PortId(ports.filmThickness), 0.0, "Thin Film Thickness") iferr_return;
	maxon::Float64 filmFactor = 1.0;	// nanometres in both
	NumberInput filmIor = read.NumberWithTexture(PortId(ports.filmIor), 1.5, "Thin Film IOR") iferr_return;

	const NumberInput coatWeight = read.NumberWithTexture(PortId(ports.coatWeight), 0.0, "Coat Weight") iferr_return;
	const ColorInput coatColor = read.ColorWithTexture(PortId(ports.coatColor), cinema::Vector(1.0), "Coat Color") iferr_return;
	NumberInput coatRoughness = read.NumberWithTexture(PortId(ports.coatRoughness), 0.0, "Coat Roughness") iferr_return;
	const maxon::Bool coatGlossiness = read.Switch(PortId(ports.coatGlossiness), false) iferr_return;
	NumberInput coatIor = read.NumberWithTexture(PortId(ports.coatIor), 1.5, "Coat IOR") iferr_return;

	NumberInput emissionWeight = read.NumberWithTexture(PortId(ports.emissionWeight), 0.0, "Emission Weight") iferr_return;
	ColorInput emissionColor = read.ColorWithTexture(PortId(ports.emissionColor), cinema::Vector(1.0), "Emission Color") iferr_return;

	ColorInput opacity;
	if (openPbr)
	{
		// A number in OpenPBR.
		const NumberInput number = read.NumberWithTexture(PortId(ports.opacity), 1.0, "Opacity") iferr_return;
		opacity.value = cinema::Vector(number.value);
		opacity.texture = number.texture;
	}
	else
	{
		opacity = read.ColorWithTexture(PortId(ports.opacity), cinema::Vector(1.0), "Opacity") iferr_return;
	}
	const ColorInput overall = read.ColorWithTexture(PortId(ports.overall), cinema::Vector(1.0), "Overall Tint") iferr_return;
	const maxon::Bool overallOnEmission = read.Switch(PortId(ports.overallOnEmission), false) iferr_return;

	const NodeOutput normal = read.Bump(PortId(ports.bump), "Bump Map") iferr_return;
	const NodeOutput coatNormal = read.Bump(PortId(ports.coatBump), "Coat Bump Map") iferr_return;

	// Every other input with something wired into it is named: the switches, sample counts and depths, and what the Principled
	// BSDF has no socket for (the coat's anisotropy, the transmission's roughness, depth, scatter and dispersion, the
	// anisotropy's orientation, "Thin Walled").
	{
		maxon::BaseArray<maxon::Id> followed;
		for (const maxon::Char* const port : { ports.baseColor, ports.baseWeight, ports.diffuseRoughness, ports.metalness, ports.reflWeight, ports.reflColor,
			ports.reflRoughness, ports.reflIor, ports.aniso, ports.anisoRotation, ports.refrWeight, ports.refrColor, ports.sssAmount, ports.sssColor, ports.sssRadius,
			ports.sssScale, ports.sssPhase, ports.sheenWeight, ports.sheenColor, ports.sheenRoughness, ports.filmThickness, ports.filmIor, ports.coatWeight,
			ports.coatColor, ports.coatRoughness, ports.coatIor, ports.emissionWeight, ports.emissionColor, ports.opacity, ports.overall, ports.bump, ports.coatBump })
		{
			if (port)
			{
				followed.Append(maxon::Id(port)) iferr_return;
			}
		}
		read.NameOtherWires(followed, openPbr ? "OpenPBR Material" : ports.fresnelMode ? "Material" : "Standard Material") iferr_return;
	}

	if (openPbr)
	{
		// Thin film in micrometres, only with a weight; dispersion only with its weight; emission
		// luminance in nits: Redshift renders 683 nits as 1 (measured: 1000 nits of white render 1.465).
		const maxon::Float64 filmWeight = read.Number(maxon::Id(RS_NODE "openpbrmaterial.thin_film_weight"), 0.0) iferr_return;
		filmFactor = 1000.0;
		if (filmWeight <= 0.0)
			filmThickness = NumberInput();
		if (filmWeight > 0.0 && filmWeight < 1.0)
			read.Warn("the thin film's weight between 0 and 1 is not translated; the film covers the whole surface."_s);
		const maxon::Float64 dispersionWeight = read.Number(maxon::Id(RS_NODE "openpbrmaterial.transmission_dispersion_scale"), 0.0) iferr_return;
		if (dispersionWeight <= 0.0)
			dispersion = 0.0;
		emissionWeight.value /= 683.0;
		if (emissionWeight.texture.IsValid())
		{
			const maxon::Int nits = graph.Add("ShaderNodeMath") iferr_return;
			graph.SetProperty(nits, "operation", "DIVIDE"_s);
			graph.Link(emissionWeight.texture, nits, "Value") iferr_return;
			graph.SetInput(nits, "Value_001", 683.0);
			emissionWeight.texture = NodeOutput { nits, "Value"_s };
		}
		const cinema::Vector scatter = read.Color(maxon::Id(RS_NODE "openpbrmaterial.transmission_scatter"), cinema::Vector(0.0)) iferr_return;
		if (scatter != cinema::Vector(0.0))
			read.Warn("the transmission's scattering is not translated."_s);
		const maxon::Float64 coatDarkening = read.Number(maxon::Id(RS_NODE "openpbrmaterial.coat_darkening"), 1.0) iferr_return;
		if (coatDarkening > 0.0 && (coatWeight.value > 0.0 || coatWeight.texture.IsValid()))
			read.Warn("the coat's darkening of the base is not translated; the base under the coat renders brighter than in Redshift."_s);
		const maxon::Float64 coatAniso = read.Number(maxon::Id(RS_NODE "openpbrmaterial.coat_roughness_anisotropy"), 0.0) iferr_return;
		if (coatAniso != 0.0)
			read.Warn("the coat's anisotropy is not translated."_s);
	}

	// --- what the Principled BSDF cannot do
	if (refrRoughness > 0.0)
		read.Warn("the transmission's own extra roughness is not translated; the reflection roughness blurs both."_s);
	if (refrDepth > 0.0)
		read.Warn("the transmission depth is not translated; the transmission colour tints the surface, whatever the thickness."_s);
	if (dispersion > 0.0)
		read.Warn("dispersion is not translated."_s);
	if (thinWalled)
		read.Warn("\"Thin Walled\" is not translated; the object refracts as a solid."_s);

	// --- build
	if (reflGlossiness)
	{
		InvertNumber(graph, reflRoughness) iferr_return;
	}
	if (sheenGlossiness)
	{
		InvertNumber(graph, sheenRoughness) iferr_return;
	}
	if (coatGlossiness)
	{
		InvertNumber(graph, coatRoughness) iferr_return;
	}
	// The numbers as the Principled BSDF takes them; what is wired into one of them is linked as it is (a wired anisotropy
	// below 0 does not turn the highlight: the sign of a texture is not known here).
	ior.value = maxon::Max(1.0, ior.value);
	filmIor.value = maxon::Max(1.0, filmIor.value);
	coatIor.value = maxon::Max(1.0, coatIor.value);
	// A negative anisotropy stretches the highlight the other way: a quarter turn.
	if (anisotropy.value < 0.0 && !anisotropy.texture.IsValid())
	{
		anisotropyRotation.value += 0.25;
		if (anisotropyRotation.texture.IsValid())
		{
			const maxon::Int turned = graph.Add("ShaderNodeMath") iferr_return;
			graph.SetProperty(turned, "operation", "ADD"_s);
			graph.Link(anisotropyRotation.texture, turned, "Value") iferr_return;
			graph.SetInput(turned, "Value_001", 0.25);
			anisotropyRotation.texture = NodeOutput { turned, "Value"_s };
		}
	}
	anisotropy.value = maxon::Clamp01(maxon::Abs(anisotropy.value));
	sssAmount.value = maxon::Clamp01(sssAmount.value);
	sssPhase.value = maxon::Clamp01(sssPhase.value);
	if (anisotropyRotation.texture.IsValid() && anisotropy.value == 0.0 && !anisotropy.texture.IsValid())
		anisotropyRotation.texture = NodeOutput();	// nothing to turn
	if (overallOnEmission)
	{
		emissionColor = Multiply(graph, emissionColor, overall) iferr_return;
	}

	const maxon::Float64 metresPerUnit = Coords::FromDocument(exporter.GetDocument()).GetScale();
	// One Principled BSDF with everything but the base colour and the transmission.
	auto principled = [&](const ColorInput& color, maxon::Float64 transmission) -> maxon::Result<maxon::Int>
	{
		iferr_scope;
		const maxon::Int bsdf = graph.Add("ShaderNodeBsdfPrincipled") iferr_return;
		SetColor(graph, bsdf, "Base Color", color) iferr_return;
		graph.SetInput(bsdf, "Transmission Weight", transmission);
		SetNumber(graph, bsdf, "Diffuse Roughness", diffuseRoughness) iferr_return;
		SetNumber(graph, bsdf, "Metallic", metalness) iferr_return;

		// A reflection weight of 1 is the Principled BSDF's specular level of 0.5.
		SetNumber(graph, bsdf, "Specular IOR Level", reflWeight, 0.5) iferr_return;
		SetColor(graph, bsdf, "Specular Tint", reflColor) iferr_return;
		SetNumber(graph, bsdf, "Roughness", reflRoughness) iferr_return;
		SetNumber(graph, bsdf, "IOR", ior) iferr_return;
		SetNumber(graph, bsdf, "Anisotropic", anisotropy) iferr_return;
		SetNumber(graph, bsdf, "Anisotropic Rotation", anisotropyRotation) iferr_return;

		SetNumber(graph, bsdf, "Subsurface Weight", sssAmount) iferr_return;
		SetColor(graph, bsdf, "Subsurface Radius", sssRadius) iferr_return;
		SetNumber(graph, bsdf, "Subsurface Scale", sssScale, metresPerUnit) iferr_return;	// document units in Redshift
		SetNumber(graph, bsdf, "Subsurface Anisotropy", sssPhase) iferr_return;

		SetNumber(graph, bsdf, "Sheen Weight", sheenWeight) iferr_return;
		SetColor(graph, bsdf, "Sheen Tint", sheenColor) iferr_return;
		SetNumber(graph, bsdf, "Sheen Roughness", sheenRoughness) iferr_return;

		SetNumber(graph, bsdf, "Thin Film Thickness", filmThickness, filmFactor) iferr_return;
		SetNumber(graph, bsdf, "Thin Film IOR", filmIor) iferr_return;

		SetNumber(graph, bsdf, "Coat Weight", coatWeight) iferr_return;
		SetColor(graph, bsdf, "Coat Tint", coatColor) iferr_return;
		SetNumber(graph, bsdf, "Coat Roughness", coatRoughness) iferr_return;
		SetNumber(graph, bsdf, "Coat IOR", coatIor) iferr_return;

		SetColor(graph, bsdf, "Emission Color", emissionColor) iferr_return;
		SetNumber(graph, bsdf, "Emission Strength", emissionWeight) iferr_return;

		graph.SetInput(bsdf, "Alpha", maxon::Clamp01((opacity.value.x + opacity.value.y + opacity.value.z) / 3.0));
		if (opacity.texture.IsValid())
		{
			graph.Link(opacity.texture, bsdf, "Alpha") iferr_return;
		}

		if (normal.IsValid())
		{
			graph.Link(normal, bsdf, "Normal") iferr_return;
		}
		if (coatNormal.IsValid())
		{
			graph.Link(coatNormal, bsdf, "Coat Normal") iferr_return;
		}
		return bsdf;
	};

	// The Principled BSDF has one colour for diffuse, subsurface and transmission, where Redshift
	// has three and layers them: transmission below, the rest on top by (1 - transmission weight).
	// So the part that transmits and the part that does not are two BSDFs, mixed by that weight.
	ColorInput weight;
	weight.value = cinema::Vector(baseWeight.value);
	weight.texture = baseWeight.texture;
	ColorInput opaqueColor = Multiply(graph, baseColor, weight) iferr_return;
	opaqueColor = MixColors(graph, opaqueColor, sssColor, sssAmount) iferr_return;
	opaqueColor = Multiply(graph, opaqueColor, overall) iferr_return;
	const maxon::Bool transmits = refrWeight.texture.IsValid() || refrWeight.value > 0.0;
	const maxon::Bool onlyTransmits = !refrWeight.texture.IsValid() && refrWeight.value >= 1.0;

	NodeOutput glass;
	if (transmits)
	{
		const ColorInput glassColor = Multiply(graph, refrColor, overall) iferr_return;
		const maxon::Int bsdf = principled(glassColor, 1.0) iferr_return;
		// Redshift lets light through a transmitting surface as a tinted, straight shadow; Cycles
		// would need caustics for that, which stay noisy for a long time. So for shadow rays, and
		// for the rays that gather bounced light, the surface is plainly transparent.
		const maxon::Int path = graph.Add("ShaderNodeLightPath") iferr_return;
		const maxon::Int either = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(either, "operation", "MAXIMUM"_s);
		graph.Link(NodeOutput { path, "Is Shadow Ray"_s }, either, "Value") iferr_return;
		graph.Link(NodeOutput { path, "Is Diffuse Ray"_s }, either, "Value_001") iferr_return;
		const maxon::Int transparent = graph.Add("ShaderNodeBsdfTransparent") iferr_return;
		SetColor(graph, transparent, "Color", glassColor) iferr_return;
		const maxon::Int mix = graph.Add("ShaderNodeMixShader") iferr_return;
		graph.Link(NodeOutput { either, "Value"_s }, mix, "Fac") iferr_return;
		graph.Link(NodeOutput { bsdf, "BSDF"_s }, mix, 1) iferr_return;
		graph.Link(NodeOutput { transparent, "BSDF"_s }, mix, 2) iferr_return;
		glass = NodeOutput { mix, "Shader"_s };
	}
	if (onlyTransmits)
	{
		surface = glass;
		return true;
	}
	const maxon::Int opaque = principled(opaqueColor, 0.0) iferr_return;
	if (!transmits)
	{
		surface = NodeOutput { opaque, "BSDF"_s };
		return true;
	}
	const maxon::Int layers = graph.Add("ShaderNodeMixShader") iferr_return;
	graph.SetInput(layers, "Fac", maxon::Clamp01(refrWeight.value));
	if (refrWeight.texture.IsValid())
	{
		graph.Link(refrWeight.texture, layers, "Fac") iferr_return;
	}
	graph.Link(NodeOutput { opaque, "BSDF"_s }, layers, 1) iferr_return;
	graph.Link(glass, layers, 2) iferr_return;
	surface = NodeOutput { layers, "Shader"_s };
	return true;
}

// The node wired into a port of the Redshift Output (its surface, its displacement).
static maxon::Result<maxon::GraphNode> OutputSurface(const maxon::nodes::NodesGraphModelRef& model, const maxon::Id& portId = maxon::Id("com.redshift3d.redshift4c4d.node.output.surface"))
{
	iferr_scope;
	maxon::GraphNode found;
	const maxon::GraphNode root = model.GetViewRoot();
	root.GetInnerNodes(maxon::NODE_KIND::NODE, false, [&found, &portId](const maxon::GraphNode& node) -> maxon::Result<maxon::Bool>
		{
			iferr_scope;
			const maxon::IdAndVersion asset = OptOrDefault(node.GetValue<decltype(maxon::nodes::AssetId)>()) iferr_return;
			if (asset.Get<0>() != maxon::Id("com.redshift3d.redshift4c4d.node.output"))
				return true;
			const maxon::GraphNode inputs = node.GetInputs() iferr_return;
			const maxon::GraphNode port = inputs.FindChild(portId) iferr_return;
			if (!port.IsValid())
				return true;
			maxon::GraphNode output;
			port.GetConnections(maxon::PORT_DIR::INPUT, [&output](const maxon::GraphConnection& connection) -> maxon::Result<maxon::Bool>
				{
					output = connection.first;
					return false;
				}) iferr_return;
			// Through Wire Rerouters and across the borders of groups, as the wires between nodes (RedshiftNodes::Find).
			output = ThroughBorders(output) iferr_return;
			if (output.IsValid())
			{
				found = output.GetAncestor(maxon::NODE_KIND::NODE) iferr_return;
			}
			return false;
		}) iferr_return;
	return found;
}

static maxon::Result<maxon::GraphNode> WiredNode(const maxon::GraphNode& node, const maxon::Id& port)
{
	iferr_scope;
	const maxon::GraphNode inputs = node.GetInputs() iferr_return;
	const maxon::GraphNode input = inputs.FindChild(port) iferr_return;
	return RedshiftNodes::SourceNode(input);
}

// Incandescent: colour (or a black body's) times its radiance, as an Emission shader (measured: 1
// renders 1); the ray multipliers by ray type; its alpha lets what is behind show through.
static maxon::Result<maxon::Bool> BuildIncandescent(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material, RedshiftNodes& nodes,
	const maxon::GraphNode& node, NodeOutput& surface)
{
	iferr_scope;
	const maxon::GraphNode inputs = node.GetInputs() iferr_return;
	RedshiftReader read(exporter, graph, material, nodes, inputs);
#define IN(name) maxon::Id(RS_NODE "incandescent." name)
	const maxon::Int mode = read.Integer(IN("colormode"), 0) iferr_return;
	const ColorInput color = read.ColorWithTexture(IN("color"), cinema::Vector(1.0), "Color") iferr_return;
	const NumberInput intensity = read.NumberWithTexture(IN("intensity"), 1.0, "Radiance") iferr_return;
	const NumberInput temperature = read.NumberWithTexture(IN("temperature"), 6500.0, "Temperature") iferr_return;
	const NumberInput alpha = read.NumberWithTexture(IN("alpha"), 1.0, "Alpha") iferr_return;
	const maxon::Bool doubleSided = read.Switch(IN("doublesided"), true) iferr_return;
	const maxon::Float64 reflectScale = read.Number(IN("reflectscale"), 1.0) iferr_return;
	const maxon::Float64 refractScale = read.Number(IN("refractscale"), 1.0) iferr_return;
	const maxon::Float64 giScale = read.Number(IN("giscale"), 1.0) iferr_return;
	const maxon::Int alphaMode = read.Integer(IN("alphamode"), 1) iferr_return;
	const maxon::Bool additive = read.Switch(IN("additive_blend"), false) iferr_return;
#undef IN
	static const maxon::Char* const FOLLOWED[] = { RS_NODE "incandescent.color", RS_NODE "incandescent.intensity", RS_NODE "incandescent.temperature",
		RS_NODE "incandescent.alpha" };
	read.NameOtherWires(FOLLOWED, "Incandescent material") iferr_return;
	if (alphaMode == 0)
		read.Warn("the Incandescent material's alpha replaces the picture's alpha in Redshift; here it lets what is behind show through."_s);
	if (additive)
		read.Warn("the Incandescent material's additive blend is not translated."_s);
	const maxon::Int emission = graph.Add("ShaderNodeEmission") iferr_return;
	if (mode == 1)
	{
		const maxon::Int body = graph.Add("ShaderNodeBlackbody") iferr_return;
		SetNumber(graph, body, "Temperature", temperature) iferr_return;
		graph.Link(NodeOutput { body, "Color"_s }, emission, "Color") iferr_return;
	}
	else
	{
		SetColor(graph, emission, "Color", color) iferr_return;
	}
	NodeOutput strength;
	graph.SetInput(emission, "Strength", intensity.value);
	if (intensity.texture.IsValid())
		strength = intensity.texture;
	if (reflectScale != 1.0 || refractScale != 1.0 || giScale != 1.0)
	{
		// 1 + (r - 1) glossy + (t - 1) transmission + (g - 1) diffuse rays, times the radiance.
		const maxon::Int path = graph.Add("ShaderNodeLightPath") iferr_return;
		NodeOutput factor;
		const struct { const maxon::Char* ray; maxon::Float64 scale; } rays[] = {
			{ "Is Glossy Ray", reflectScale }, { "Is Transmission Ray", refractScale }, { "Is Diffuse Ray", giScale } };
		for (const auto& ray : rays)
		{
			if (ray.scale == 1.0)
				continue;
			const maxon::Int add = graph.Add("ShaderNodeMath") iferr_return;
			graph.SetProperty(add, "operation", "MULTIPLY_ADD"_s);
			graph.Link(NodeOutput { path, maxon::String(ray.ray) }, add, "Value") iferr_return;
			graph.SetInput(add, "Value_001", ray.scale - 1.0);
			if (factor.IsValid())
			{
				graph.Link(factor, add, "Value_002") iferr_return;
			}
			else
			{
				graph.SetInput(add, "Value_002", 1.0);
			}
			factor = NodeOutput { add, "Value"_s };
		}
		const maxon::Int times = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(times, "operation", "MULTIPLY"_s);
		graph.Link(factor, times, "Value") iferr_return;
		graph.SetInput(times, "Value_001", intensity.value);
		if (strength.IsValid())
		{
			graph.Link(strength, times, "Value_001") iferr_return;
		}
		strength = NodeOutput { times, "Value"_s };
	}
	if (strength.IsValid())
	{
		graph.Link(strength, emission, "Strength") iferr_return;
	}
	NodeOutput result { emission, "Emission"_s };
	if (!doubleSided)
	{
		// The back emits nothing.
		const maxon::Int geometry = graph.Add("ShaderNodeNewGeometry") iferr_return;
		const maxon::Int black = graph.Add("ShaderNodeBsdfDiffuse") iferr_return;
		graph.SetInput(black, "Color", cinema::Vector(0.0));
		const maxon::Int sides = graph.Add("ShaderNodeMixShader") iferr_return;
		graph.Link(NodeOutput { geometry, "Backfacing"_s }, sides, "Fac") iferr_return;
		graph.Link(result, sides, 1) iferr_return;
		graph.Link(NodeOutput { black, "BSDF"_s }, sides, 2) iferr_return;
		result = NodeOutput { sides, "Shader"_s };
	}
	if (alpha.texture.IsValid() || alpha.value < 1.0)
	{
		const maxon::Int transparent = graph.Add("ShaderNodeBsdfTransparent") iferr_return;
		const maxon::Int mix = graph.Add("ShaderNodeMixShader") iferr_return;
		graph.SetInput(mix, "Fac", maxon::Clamp01(alpha.value));
		if (alpha.texture.IsValid())
		{
			graph.Link(alpha.texture, mix, "Fac") iferr_return;
		}
		graph.Link(NodeOutput { transparent, "BSDF"_s }, mix, 1) iferr_return;
		graph.Link(result, mix, 2) iferr_return;
		result = NodeOutput { mix, "Shader"_s };
	}
	surface = result;
	return true;
}

// Sprite: the material wired into it where its stencil file reaches the threshold, transparent
// elsewhere (measured: a hard cut at the threshold on the file's own values, which are read as
// data); the stencil follows the UV map, tiled by its repeats.
static maxon::Result<maxon::Bool> BuildSprite(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material, RedshiftNodes& nodes,
	const maxon::GraphNode& node, NodeOutput& surface, maxon::Int depth)
{
	iferr_scope;
	const maxon::GraphNode inputs = node.GetInputs() iferr_return;
	RedshiftReader read(exporter, graph, material, nodes, inputs);
	const maxon::GraphNode inner = WiredNode(node, maxon::Id(RS_NODE "sprite.input")) iferr_return;
	NodeOutput shown;
	if (inner.IsValid())
	{
		const maxon::Bool built = BuildSurfaceNode(exporter, graph, material, nodes, inner, shown, depth + 1) iferr_return;
		if (!built)
			return false;
	}
	else
	{
		read.Warn("the Sprite material has no material wired into it; it renders black where the stencil is opaque."_s);
		const maxon::Int black = graph.Add("ShaderNodeBsdfDiffuse") iferr_return;
		graph.SetInput(black, "Color", cinema::Vector(0.0));
		shown = NodeOutput { black, "BSDF"_s };
	}
	static const maxon::Char* const FOLLOWED[] = { RS_NODE "sprite.input" };
	read.NameOtherWires(FOLLOWED, "Sprite material") iferr_return;
	const maxon::String image = nodes.FileImage(node, "sprite"_s, false, "the material's surface", "Sprite") iferr_return;
	if (image.IsEmpty())
	{
		surface = shown;
		return true;
	}
	if (!exporter.GetCurrentMapping().IsPlain())
		read.Warn("the Sprite material's stencil is read on the object's UV map: the texture tag's placement is not translated for it."_s);
	const maxon::Int mode = read.Integer(maxon::Id(RS_NODE "sprite.mode"), 0) iferr_return;
	const maxon::Float64 threshold = read.Number(maxon::Id(RS_NODE "sprite.threshold"), 0.5) iferr_return;
	const maxon::Vector2d repeats = read.Pair(maxon::Id(RS_NODE "sprite.repeats"), maxon::Vector2d(1.0)) iferr_return;
	const maxon::Int texture = graph.Add("ShaderNodeTexImage") iferr_return;
	graph.SetProperty(texture, "image", image);
	if (repeats != maxon::Vector2d(1.0))
	{
		const maxon::Int coordinates = graph.Add("ShaderNodeTexCoord") iferr_return;
		const maxon::Int mapping = graph.Add("ShaderNodeMapping") iferr_return;
		graph.SetInput(mapping, "Scale", cinema::Vector(repeats.x, repeats.y, 1.0));
		graph.Link(NodeOutput { coordinates, "UV"_s }, mapping, "Vector") iferr_return;
		graph.Link(NodeOutput { mapping, "Vector"_s }, texture, "Vector") iferr_return;
	}
	NodeOutput value { texture, "Alpha"_s };
	if (mode == 0)
	{
		// The intensity: the mean of the three channels.
		const maxon::Int mean = graph.Add("ShaderNodeVectorMath") iferr_return;
		graph.SetProperty(mean, "operation", "DOT_PRODUCT"_s);
		graph.Link(NodeOutput { texture, "Color"_s }, mean, "Vector") iferr_return;
		graph.SetInput(mean, "Vector_001", cinema::Vector(1.0 / 3.0));
		value = NodeOutput { mean, "Value"_s };
	}
	// 1 where the value reaches the threshold: not (value < threshold).
	const maxon::Int below = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(below, "operation", "LESS_THAN"_s);
	graph.Link(value, below, "Value") iferr_return;
	graph.SetInput(below, "Value_001", threshold);
	const maxon::Int transparent = graph.Add("ShaderNodeBsdfTransparent") iferr_return;
	const maxon::Int mix = graph.Add("ShaderNodeMixShader") iferr_return;
	graph.Link(NodeOutput { below, "Value"_s }, mix, "Fac") iferr_return;
	graph.Link(shown, mix, 1) iferr_return;
	graph.Link(NodeOutput { transparent, "BSDF"_s }, mix, 2) iferr_return;
	surface = NodeOutput { mix, "Shader"_s };
	return true;
}

// The Material Blender (0.3.0): its base material, then each of its six layers mixed over what is below by the layer's
// blend colour (its mean as Blender's Mix Shader takes one number; a colour that is not grey is approximated so), or added
// times the blend colour where the layer is additive. A layer or the base that is no material node this file reads is named
// and left out.
static maxon::Result<maxon::Bool> BuildMaterialBlender(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material, RedshiftNodes& nodes,
	const maxon::GraphNode& blender, NodeOutput& surface, maxon::Int depth)
{
	iferr_scope;
	const maxon::GraphNode inputs = blender.GetInputs() iferr_return;
	const maxon::GraphNode basePort = inputs.FindChild(maxon::Id(RS_NODE "materialblender.basecolor")) iferr_return;
	const maxon::GraphNode base = RedshiftNodes::SourceNode(basePort) iferr_return;
	NodeOutput below;
	if (base.IsValid())
	{
		const maxon::Bool built = BuildSurfaceNode(exporter, graph, material, nodes, base, below, depth + 1) iferr_return;
		if (!built)
		{
			const maxon::String kind = RedshiftNodes::ShortName(base) iferr_return;
			exporter.Warn(FormatString("Material \"@\": the \"@\" node at the base of its Material Blender is not translated; the base is black.", material->GetName(), kind));
		}
	}
	if (!below.IsValid())
	{
		const maxon::Int black = graph.Add("ShaderNodeBsdfDiffuse") iferr_return;
		graph.SetInput(black, "Color", cinema::Vector(0.0));
		below = NodeOutput { black, "BSDF"_s };
	}
	RedshiftReader read(exporter, graph, material, nodes, inputs);
#define MB RS_NODE "materialblender."
	static const maxon::Char* const FOLLOWED[] = { MB "basecolor", MB "layercolor1", MB "blendcolor1", MB "layercolor2", MB "blendcolor2", MB "layercolor3",
		MB "blendcolor3", MB "layercolor4", MB "blendcolor4", MB "layercolor5", MB "blendcolor5", MB "layercolor6", MB "blendcolor6" };
#undef MB
	read.NameOtherWires(FOLLOWED, "Material Blender") iferr_return;
	for (maxon::Int layer = 1; layer <= 6; ++layer)
	{
		maxon::Id layerId;
		layerId.Init(FormatString("@materialblender.layercolor@", maxon::String(RS_NODE), layer)) iferr_return;
		const maxon::GraphNode layerPort = inputs.FindChild(layerId) iferr_return;
		const maxon::GraphNode layerNode = RedshiftNodes::SourceNode(layerPort) iferr_return;
		if (!layerNode.IsValid())
			continue;
		maxon::Id blendId;
		blendId.Init(FormatString("@materialblender.blendcolor@", maxon::String(RS_NODE), layer)) iferr_return;
		maxon::Id additiveId;
		additiveId.Init(FormatString("@materialblender.additivemode@", maxon::String(RS_NODE), layer)) iferr_return;
		const ColorInput blend = read.ColorWithTexture(blendId, cinema::Vector(0.0), "Material Blender") iferr_return;
		const maxon::Float64 constant = (blend.value.x + blend.value.y + blend.value.z) / 3.0;
		// A layer that does not show is not built: its nodes and pictures would be made for nothing.
		if (!blend.texture.IsValid() && constant <= 0.0)
			continue;
		NodeOutput shown;
		const maxon::Bool built = BuildSurfaceNode(exporter, graph, material, nodes, layerNode, shown, depth + 1) iferr_return;
		if (!built || !shown.IsValid())
		{
			const maxon::String kind = RedshiftNodes::ShortName(layerNode) iferr_return;
			exporter.Warn(FormatString("Material \"@\": the \"@\" node of layer @ of its Material Blender is not translated; the layer is left out.", material->GetName(), kind, layer));
			continue;
		}
		const maxon::Bool additive = read.Switch(additiveId, false) iferr_return;
		// The blend colour as one number: its mean.
		NodeOutput factor;
		if (blend.texture.IsValid())
		{
			const maxon::Int mean = graph.Add("ShaderNodeVectorMath") iferr_return;
			graph.SetProperty(mean, "operation", "DOT_PRODUCT"_s);
			graph.Link(blend.texture, mean, "Vector") iferr_return;
			graph.SetInput(mean, "Vector_001", cinema::Vector(1.0 / 3.0));
			factor = NodeOutput { mean, "Value"_s };
		}
		if (additive)
		{
			// The layer added times its blend colour: a Mix Shader with a black (no) shader scales it.
			const maxon::Int none = graph.Add("ShaderNodeMixShader") iferr_return;
			if (factor.IsValid())
			{
				graph.Link(factor, none, "Fac") iferr_return;
			}
			else
			{
				graph.SetInput(none, "Fac", constant);
			}
			graph.Link(shown, none, 2) iferr_return;
			const maxon::Int add = graph.Add("ShaderNodeAddShader") iferr_return;
			graph.Link(below, add, maxon::Int(0)) iferr_return;
			graph.Link(NodeOutput { none, "Shader"_s }, add, 1) iferr_return;
			below = NodeOutput { add, "Shader"_s };
			continue;
		}
		const maxon::Int mix = graph.Add("ShaderNodeMixShader") iferr_return;
		if (factor.IsValid())
		{
			graph.Link(factor, mix, "Fac") iferr_return;
		}
		else
		{
			graph.SetInput(mix, "Fac", constant);
		}
		graph.Link(below, mix, 1) iferr_return;
		graph.Link(shown, mix, 2) iferr_return;
		below = NodeOutput { mix, "Shader"_s };
	}
	surface = below;
	return true;
}

// A Mix Shader of @p below and @p above by @p factor (a constant in 0..1 or what is wired).
static maxon::Result<NodeOutput> MixShaders(NodeGraph& graph, const NodeOutput& below, const NodeOutput& above, const NumberInput& factor)
{
	iferr_scope;
	const maxon::Int mix = graph.Add("ShaderNodeMixShader") iferr_return;
	graph.SetInput(mix, "Fac", maxon::Clamp01(factor.value));
	if (factor.texture.IsValid())
	{
		graph.Link(factor.texture, mix, "Fac") iferr_return;
	}
	graph.Link(below, mix, 1) iferr_return;
	graph.Link(above, mix, 2) iferr_return;
	return NodeOutput { mix, "Shader"_s };
}

// The Material Layer node (0.4.0; before, a material with one at its Output went through Cinema 4D's exchange without a
// word and came out as one bare Principled BSDF): its base material with its layer material over it by the mask (a number or
// what is wired into it), mixed (blend type 1, "Normal", the default) or added times the mask (0, "Additive"), as the Material
// Blender's layers are. Measured against Redshift: a mix by 0.3 and by 1, an addition by 0.5 and a Ray Switch's camera material
// each within 0.01 of Redshift's render (block difference). A base that is no material node this file reads is named and black; a
// layer that is none is named and left out, the base alone shows.
static maxon::Result<maxon::Bool> BuildMaterialLayer(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material, RedshiftNodes& nodes,
	const maxon::GraphNode& node, NodeOutput& surface, maxon::Int depth)
{
	iferr_scope;
	const maxon::GraphNode inputs = node.GetInputs() iferr_return;
	RedshiftReader read(exporter, graph, material, nodes, inputs);
	NodeOutput parts[2];
	static const maxon::Char* const PORTS[2] = { RS_NODE "materiallayer.basecolor", RS_NODE "materiallayer.layercolor" };
	static const maxon::Char* const NAMES[2] = { "base", "layer" };
	static const maxon::Char* const FOLLOWED[] = { RS_NODE "materiallayer.basecolor", RS_NODE "materiallayer.layercolor", RS_NODE "materiallayer.layermask" };
	read.NameOtherWires(FOLLOWED, "Material Layer") iferr_return;
	maxon::Bool leftOut = false;   // a layer material is wired, but not one that can be built
	for (maxon::Int i = 0; i < 2; ++i)
	{
		const maxon::GraphNode port = inputs.FindChild(maxon::Id(PORTS[i])) iferr_return;
		const maxon::GraphNode source = RedshiftNodes::SourceNode(port) iferr_return;
		if (!source.IsValid())
			continue;
		const maxon::Bool built = BuildSurfaceNode(exporter, graph, material, nodes, source, parts[i], depth + 1) iferr_return;
		if (!built || !parts[i].IsValid())
		{
			parts[i] = NodeOutput();
			const maxon::String kind = RedshiftNodes::ShortName(source) iferr_return;
			exporter.Warn(FormatString("Material \"@\": the \"@\" node at the @ of its Material Layer is not translated; the @.", material->GetName(), kind,
				maxon::String(NAMES[i]), i == 0 ? "base is black"_s : "layer is left out"_s));
			leftOut = i == 1;
		}
	}
	if (!parts[0].IsValid())
	{
		// No base: black, as the Material Blender's.
		const maxon::Int black = graph.Add("ShaderNodeBsdfDiffuse") iferr_return;
		graph.SetInput(black, "Color", cinema::Vector(0.0));
		parts[0] = NodeOutput { black, "BSDF"_s };
	}
	surface = parts[0];
	if (leftOut)
		return true;
	const NumberInput mask = read.NumberWithTexture(maxon::Id(RS_NODE "materiallayer.layermask"), 1.0, "Material Layer Mask") iferr_return;
	const maxon::Int type = read.Integer(maxon::Id(RS_NODE "materiallayer.layerblendtype"), 1) iferr_return;
	if (!mask.texture.IsValid() && mask.value <= 0.0)
		return true;
	if (!parts[1].IsValid())
	{
		// No layer material: Redshift's layer is black then, and covers the base by the mask (measured: a mask of 0.6 over a red
		// base renders the base at 0.4); added, it changes nothing.
		if (type == 0)
			return true;
		const maxon::Int black = graph.Add("ShaderNodeBsdfDiffuse") iferr_return;
		graph.SetInput(black, "Color", cinema::Vector(0.0));
		parts[1] = NodeOutput { black, "BSDF"_s };
	}
	if (type == 0)
	{
		// The layer added times its mask: a Mix Shader with nothing in its first socket scales it.
		const maxon::Int none = graph.Add("ShaderNodeMixShader") iferr_return;
		graph.SetInput(none, "Fac", maxon::Clamp01(mask.value));
		if (mask.texture.IsValid())
		{
			graph.Link(mask.texture, none, "Fac") iferr_return;
		}
		graph.Link(parts[1], none, 2) iferr_return;
		const maxon::Int add = graph.Add("ShaderNodeAddShader") iferr_return;
		graph.Link(parts[0], add, maxon::Int(0)) iferr_return;
		graph.Link(NodeOutput { none, "Shader"_s }, add, 1) iferr_return;
		surface = NodeOutput { add, "Shader"_s };
		return true;
	}
	surface = MixShaders(graph, parts[0], parts[1], mask) iferr_return;
	return true;
}

// A Ray Switch with materials wired into it (0.4.0; before, such a material went through Cinema 4D's exchange without a
// word and came out as one baked picture): the camera material (its back material on back faces when switched so), replaced
// for reflection (glossy), refraction (transmission) and GI (diffuse) rays by their materials where their switch is on, by
// Blender's Light Path, as the node between colours is (redshift_nodes.cpp). False when the camera input has no material
// node: a Ray Switch between colours is no surface.
static maxon::Result<maxon::Bool> BuildRaySwitch(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material, RedshiftNodes& nodes,
	const maxon::GraphNode& node, NodeOutput& surface, maxon::Int depth)
{
	iferr_scope;
	const maxon::GraphNode inputs = node.GetInputs() iferr_return;
	const RedshiftReader read(exporter, graph, material, nodes, inputs);
#define RAY RS_NODE "rayswitch."
	static const maxon::Char* const FOLLOWED[] = { RAY "cameracolor", RAY "cameracolorback", RAY "gicolor", RAY "gicolorback", RAY "reflectioncolor",
		RAY "reflectioncolorback", RAY "refractioncolor", RAY "refractioncolorback" };
#undef RAY
	maxon::Int geometry = NOTOK;
	maxon::Int path = NOTOK;
	// The material wired into the input @p name; invalid when nothing is wired or what is wired is no material node (named
	// when @p say).
	auto wired = [&](const maxon::String& name, maxon::Bool say) -> maxon::Result<NodeOutput>
	{
		iferr_scope;
		maxon::Id id;
		id.Init(maxon::String(RS_NODE "rayswitch.") + name) iferr_return;
		const maxon::GraphNode port = inputs.FindChild(id) iferr_return;
		const maxon::GraphNode source = RedshiftNodes::SourceNode(port) iferr_return;
		NodeOutput shader;
		if (!source.IsValid())
			return shader;
		const maxon::Bool built = BuildSurfaceNode(exporter, graph, material, nodes, source, shader, depth + 1) iferr_return;
		if (built && shader.IsValid())
			return shader;
		if (say)
		{
			const maxon::String kind = RedshiftNodes::ShortName(source) iferr_return;
			exporter.Warn(FormatString("Material \"@\": the \"@\" node wired into the input \"@\" of the Ray Switch at its Output is not a material node this translation "
				"reads; the camera's material is used there.", material->GetName(), kind, name));
		}
		return NodeOutput();
	};
	auto on = [&](const maxon::String& name) -> maxon::Result<maxon::Bool>
	{
		iferr_scope;
		maxon::Id id;
		id.Init(maxon::String(RS_NODE "rayswitch.") + name) iferr_return;
		return read.Switch(id, false);
	};
	// One kind of ray: its material, with its back material on back faces when switched so.
	auto sided = [&](const maxon::Char* kind, maxon::Bool say) -> maxon::Result<NodeOutput>
	{
		iferr_scope;
		const NodeOutput front = wired(maxon::String(kind) + "color"_s, say) iferr_return;
		const maxon::Bool twoSided = on(maxon::String(kind) + "switchfrontback"_s) iferr_return;
		if (!front.IsValid() || !twoSided)
			return front;
		const NodeOutput back = wired(maxon::String(kind) + "colorback"_s, true) iferr_return;
		if (!back.IsValid())
			return front;
		if (geometry == NOTOK)
		{
			geometry = graph.Add("ShaderNodeNewGeometry") iferr_return;
		}
		NumberInput backfacing;
		backfacing.texture = NodeOutput { geometry, "Backfacing"_s };
		return MixShaders(graph, front, back, backfacing);
	};
	NodeOutput result = sided("camera", false) iferr_return;
	if (!result.IsValid())
		return false;
	read.NameOtherWires(FOLLOWED, "Ray Switch") iferr_return;
	struct Kind { const maxon::Char* name; const maxon::Char* ray; };
	static const Kind KINDS[] = { { "gi", "Is Diffuse Ray" }, { "reflection", "Is Glossy Ray" }, { "refraction", "Is Transmission Ray" } };
	for (const Kind& kind : KINDS)
	{
		const maxon::Bool switched = on(maxon::String(kind.name) + "switch"_s) iferr_return;
		if (!switched)
			continue;
		const NodeOutput other = sided(kind.name, true) iferr_return;
		if (!other.IsValid())
			continue;
		if (path == NOTOK)
		{
			path = graph.Add("ShaderNodeLightPath") iferr_return;
		}
		NumberInput ray;
		ray.texture = NodeOutput { path, maxon::String(kind.ray) };
		result = MixShaders(graph, result, other, ray) iferr_return;
	}
	surface = result;
	return true;
}

// A material node: the Standard Material, OpenPBR, Incandescent, Sprite, the Material Blender, a Material Layer, a Ray Switch
// between materials, or a Store To AOV node in front of one of them. False for any other.
static maxon::Result<maxon::Bool> BuildSurfaceNode(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material, RedshiftNodes& nodes,
	const maxon::GraphNode& start, NodeOutput& surface, maxon::Int depth)
{
	iferr_scope;
	maxon::GraphNode node = start;
	if (depth > 8)
	{
		exporter.Warn(FormatString("Material \"@\": its material nodes are nested more than 8 deep; what lies deeper is not translated.", material->GetName()));
		return false;
	}
	for (maxon::Int hop = 0; hop < 16 && node.IsValid(); ++hop)
	{
		const maxon::String name = RedshiftNodes::ShortName(node) iferr_return;
		if (name != "storecolortoaov"_s && name != "storescalartoaov"_s && name != "storeintegertoaov"_s)
			break;
		// Writes values into AOVs and passes its beauty input on; custom AOVs are not made.
		exporter.Warn(FormatString("Material \"@\": the \"@\" node's AOVs are not written (custom AOVs are not translated); its beauty input renders.",
			material->GetName(), name));
		maxon::Id port;
		port.Init(maxon::String(RS_NODE) + name + ".beauty_input"_s) iferr_return;
		node = WiredNode(node, port) iferr_return;
	}
	if (!node.IsValid())
		return false;
	const maxon::String name = RedshiftNodes::ShortName(node) iferr_return;
	if (name == "standardmaterial"_s)
		return BuildStandardSurface(exporter, graph, material, nodes, node, STANDARD_PORTS, surface);
	if (name == "openpbrmaterial"_s)
		return BuildStandardSurface(exporter, graph, material, nodes, node, OPENPBR_PORTS, surface);
	if (name == "material"_s)
		return BuildStandardSurface(exporter, graph, material, nodes, node, OLD_MATERIAL_PORTS, surface);
	if (name == "materialblender"_s)
		return BuildMaterialBlender(exporter, graph, material, nodes, node, surface, depth);
	if (name == "incandescent"_s)
		return BuildIncandescent(exporter, graph, material, nodes, node, surface);
	if (name == "sprite"_s)
		return BuildSprite(exporter, graph, material, nodes, node, surface, depth);
	if (name == "materiallayer"_s)
		return BuildMaterialLayer(exporter, graph, material, nodes, node, surface, depth);
	if (name == "rayswitch"_s)
		return BuildRaySwitch(exporter, graph, material, nodes, node, surface, depth);
	return false;
}

maxon::Result<maxon::Bool> BuildRedshiftSurface(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material, NodeOutput& surface,
	NodeOutput* displacement)
{
	iferr_scope;
	const maxon::Id space("com.redshift3d.redshift4c4d.class.nodespace");
	const cinema::NodeMaterial* const nodeMaterial = static_cast<const cinema::NodeMaterial*>(material);
	if (!nodeMaterial->HasSpace(space))
		return false;
	const maxon::nodes::NodesGraphModelRef model = nodeMaterial->GetGraph(space) iferr_return;
	if (!model)
		return false;
	RedshiftNodes nodes(exporter, graph, material);
	// A Displacement node into the Output (0.4.0; before, named and not displaced): Blender's Displacement node, which
	// what wears the material scales or switches off (redshift_displacement.cpp). Any other node there is named.
	const maxon::GraphNode displaced = OutputSurface(model, maxon::Id("com.redshift3d.redshift4c4d.node.output.displacement")) iferr_return;
	if (displaced.IsValid())
	{
		const maxon::String kind = RedshiftNodes::ShortName(displaced) iferr_return;
		if (kind == "displacement"_s && displacement)
		{
			NodeGraph::LabelScope scope(graph, "Displacement"_s);
			*displacement = nodes.Displacement(displaced) iferr_return;
		}
		else
		{
			exporter.Warn(FormatString("Material \"@\": the \"@\" node wired into its Output's Displacement is not translated; the surface is not displaced.",
				material->GetName(), kind));
		}
	}
	const maxon::GraphNode node = OutputSurface(model) iferr_return;
	if (!node.IsValid())
	{
		// Nothing at the Output's Surface (0.4.0: said; before, an empty Principled BSDF of the exchange without a word). A
		// light's node graph kept as a material is one of these: it has a Light node and no surface.
		// (A volume material, with its Output's Volume wired, has no surface by design: MaterialExporter::GetVolumeMaterialId.)
		const maxon::GraphNode volumeNode = OutputSurface(model, maxon::Id("com.redshift3d.redshift4c4d.node.output.volume")) iferr_return;
		if (volumeNode.IsValid())
			return false;
		maxon::Bool light = false;
		model.GetViewRoot().GetInnerNodes(maxon::NODE_KIND::NODE, false, [&light](const maxon::GraphNode& inner) -> maxon::Result<maxon::Bool>
			{
				iferr_scope;
				const maxon::String kind = RedshiftNodes::ShortName(inner) iferr_return;
				light = light || kind == "light"_s;
				return !light;
			}) iferr_return;
		exporter.Warn(FormatString("Material \"@\": @; a stand-in is rendered (Cinema 4D's own description of the material, which is an approximation).",
			material->GetName(), light ? "its graph is a Redshift light's (a Light node and nothing at its Output's Surface), not a surface"_s
			: "nothing is wired into its Output's Surface"_s));
		return false;
	}
	const maxon::Bool built = BuildSurfaceNode(exporter, graph, material, nodes, node, surface, 0) iferr_return;
	if (!built)
	{
		// (0.4.0: said; before, such a material went through the exchange without a word.)
		const maxon::String kind = RedshiftNodes::ShortName(node) iferr_return;
		exporter.Warn(FormatString("Material \"@\": the \"@\" node at its Output's Surface is not a material node this translation reads; a stand-in is rendered "
			"(Cinema 4D's own description of the material, which is an approximation).", material->GetName(), kind));
	}
	return built;
}

// The node wired into the Output's Volume of a Redshift node material; invalid for any other material.
static maxon::Result<maxon::GraphNode> VolumeNode(const cinema::BaseMaterial* material)
{
	iferr_scope;
	const maxon::Id space("com.redshift3d.redshift4c4d.class.nodespace");
	if (!material || material->GetType() != Mmaterial)
		return maxon::GraphNode();
	const cinema::NodeMaterial* const nodeMaterial = static_cast<const cinema::NodeMaterial*>(material);
	if (!nodeMaterial->HasSpace(space))
		return maxon::GraphNode();
	const maxon::nodes::NodesGraphModelRef model = nodeMaterial->GetGraph(space) iferr_return;
	if (!model)
		return maxon::GraphNode();
	return OutputSurface(model, maxon::Id("com.redshift3d.redshift4c4d.node.output.volume"));
}

maxon::Bool IsRedshiftVolumeMaterial(const cinema::BaseMaterial* material)
{
	iferr (const maxon::GraphNode node = VolumeNode(material))
		return false;
	return node.IsValid();
}

maxon::Result<maxon::Bool> BuildRedshiftVolume(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material, NodeOutput& volume)
{
	iferr_scope;
	const maxon::GraphNode node = VolumeNode(material) iferr_return;
	if (!node.IsValid())
		return false;
	const maxon::String name = RedshiftNodes::ShortName(node) iferr_return;
	if (name != "standardvolume"_s)
	{
		// The older Volume node (and anything else at the Output's Volume) is not read.
		exporter.Warn(FormatString("Material \"@\": the \"@\" node at its Output's Volume is not translated (only the Standard Volume is); "
			"the volume is shaded with the defaults.", material->GetName(), name));
		return false;
	}
	RedshiftNodes nodes(exporter, graph, material);
	volume = nodes.StandardVolume(node) iferr_return;
	return volume.IsValid();
}

} // namespace cyclesrender
