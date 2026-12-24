// SPDX-License-Identifier: Apache-2.0
// A texture set as a material of Cycles nodes (set_material.h). Reading order: SetGraph's helpers (nodes, wires, values), then what the
// maps need (Picture, the packed pictures, Source, Normal, Color, Surface, Height), then Build() and the places of the nodes.

#include "c4d.h"
#include "c4d_basematerial.h"
#include "maxon/datadescription_nodes.h"
#include "maxon/graph.h"
#include "maxon/nodesgraph.h"

#include "../materials/cycles_graph_writer.h"
#include "../nodespace/cycles_nodes.h"
#include "../nodespace/node_place.h"
#include "set_material.h"

namespace cyclesrender
{

namespace
{

// The ids of the pictures' nodes in the graph, by map.
const maxon::Char* const PICTURE_IDS[TEXTUREMAP_COUNT] =
{
	"color", "roughness", "gloss", "metalness", "specular", "normal", "bump", "height", "occlusion", "opacity", "emission", "transmission", "subsurface",
	"sheen", "coat", "coat_roughness", "coat_normal", nullptr
};

// Blender's displacement methods, by HEIGHTUSE.
const maxon::Char* const METHODS[] = { "BOTH", "DISPLACEMENT", "BUMP" };

// An output of a node of the graph.
struct SetOutput
{
	maxon::Int node = NOTOK;
	const maxon::Char* port = nullptr;

	maxon::Bool IsValid() const { return node != NOTOK; }
};

// A packed picture of the set: its Separate Color node, and what became of each channel, for the console.
struct PackedNodes
{
	const TextureSetMap* picture = nullptr;
	maxon::Int separate = NOTOK;
	maxon::String said[3];
};

const maxon::Char* const CHANNEL_PORTS[3] = { "out.red", "out.green", "out.blue" };

class SetGraph
{
public:
	SetGraph(const TextureSet& set, const SetMaterialOptions& options, const cinema::BaseDocument* doc, maxon::BaseArray<maxon::String>& notes)
		: _set(set), _options(options), _doc(doc), _notes(notes) { }

	maxon::Result<void> Build(cinema::NodeMaterial* material);

private:
	maxon::Result<maxon::Int> AddNode(const maxon::Id& id, const maxon::Char* type, const maxon::String& name);
	maxon::Result<maxon::Int> Add(const maxon::Char* id, const maxon::Char* type, const maxon::String& name = maxon::String()) { return AddNode(maxon::Id(id), type, name); }
	template <typename T> maxon::Result<void> SetValue(maxon::Int node, const maxon::Char* port, const T& value);
	maxon::Result<void> Wire(const SetOutput& from, maxon::Int node, const maxon::Char* input);

	maxon::Bool Has(TEXTUREMAP map) const { return _set.Has(map); }
	maxon::Result<SetOutput> AddPicture(const TextureSetMap& picture, const maxon::Char* id, const maxon::String& name);
	maxon::Result<void> OpenPacked();
	maxon::Result<SetOutput> Source(TEXTUREMAP map, const maxon::String& use);
	maxon::Result<void> TellPacked();
	maxon::Result<SetOutput> Normal(TEXTUREMAP map);
	maxon::Result<void> Feed(TEXTUREMAP map, const maxon::Char* input);
	maxon::Result<void> Color();
	maxon::Result<void> Surface();
	maxon::Result<void> Height();
	maxon::Result<void> Place();

	const TextureSet& _set;
	const SetMaterialOptions& _options;
	const cinema::BaseDocument* _doc;
	maxon::BaseArray<maxon::String>& _notes;

	maxon::nodes::NodesGraphModelRef _model;
	maxon::BaseArray<ColumnNode> _nodes;
	maxon::BaseArray<const CyclesNode*> _definitions;		// of each node
	maxon::BaseArray<ColumnWire> _wires;
	maxon::Int _mapping = NOTOK;
	maxon::Int _principled = NOTOK;
	maxon::Int _output = NOTOK;
	maxon::BaseArray<PackedNodes> _packed;
};

// ---- Nodes, wires, values --------------------------------------------------------------------------------------------

maxon::Result<maxon::Int> SetGraph::AddNode(const maxon::Id& id, const maxon::Char* type, const maxon::String& name)
{
	iferr_scope;
	const CyclesNode* const definition = FindCyclesNodeByType(maxon::String(type));
	if (!definition)
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, FormatString("there is no node @", maxon::String(type)));
	ColumnNode node;
	node.node = _model.AddChild(id, maxon::Id(definition->asset)) iferr_return;
	if (name.IsPopulated())
	{
		node.node.SetValue(maxon::NODE::BASE::NAME, name) iferr_return;
	}
	_nodes.Append(std::move(node)) iferr_return;
	_definitions.Append(definition) iferr_return;
	return _nodes.GetCount() - 1;
}

maxon::Result<maxon::GraphNode> FindPort(const maxon::GraphNode& list, const maxon::Char* id)
{
	iferr_scope;
	const maxon::GraphNode port = list.FindChild(maxon::Id(id)) iferr_return;
	if (!port.IsValid())
		return maxon::UnexpectedError(MAXON_SOURCE_LOCATION, FormatString("a new node has no port @", maxon::String(id)));
	return port;
}

template <typename T> maxon::Result<void> SetGraph::SetValue(maxon::Int node, const maxon::Char* port, const T& value)
{
	iferr_scope;
	const maxon::GraphNode inputs = _nodes[node].node.GetInputs() iferr_return;
	const maxon::GraphNode at = FindPort(inputs, port) iferr_return;
	at.SetPortValue(value) iferr_return;
	return maxon::OK;
}

maxon::Result<void> SetGraph::Wire(const SetOutput& from, maxon::Int node, const maxon::Char* input)
{
	iferr_scope;
	const maxon::GraphNode outputs = _nodes[from.node].node.GetOutputs() iferr_return;
	const maxon::GraphNode source = FindPort(outputs, from.port) iferr_return;
	const maxon::GraphNode inputs = _nodes[node].node.GetInputs() iferr_return;
	const maxon::GraphNode target = FindPort(inputs, input) iferr_return;
	source.Connect(target) iferr_return;
	ColumnWire wire;
	wire.from = from.node;
	wire.to = node;
	for (maxon::Int i = 0; i < _definitions[node]->inputCount; ++i)
	{
		if (maxon::CString(_definitions[node]->inputs[i].port) == maxon::CString(input))
			wire.toRow = i;
	}
	_wires.Append(wire) iferr_return;
	return maxon::OK;
}

// ---- What the maps need ----------------------------------------------------------------------------------------------

// An Image Texture node with @p picture, on the shared Mapping node.
maxon::Result<SetOutput> SetGraph::AddPicture(const TextureSetMap& picture, const maxon::Char* id, const maxon::String& name)
{
	iferr_scope;
	SetOutput output;
	output.node = Add(id, "ShaderNodeTexImage", name) iferr_return;
	output.port = "out.color";
	const maxon::Url file = MakeImageUrl(_doc, picture.path.GetString()) iferr_return;
	SetValue(output.node, "prop.image_file", file) iferr_return;
	SetValue(output.node, "prop.image_colorspace", maxon::Id(picture.colorSpace)) iferr_return;
	if (picture.image.source != IMAGESOURCE::FILE)
	{
		SetImageSequence(_nodes[output.node].node, MakeImageSequence(picture.image, _doc)) iferr_return;
	}
	SetOutput place;
	place.node = _mapping;
	place.port = "out.vector";
	Wire(place, output.node, "in.vector") iferr_return;
	return output;
}

// The ids of a packed layout's further nodes.
maxon::Result<maxon::Id> PackedId(const PackedLayout& layout, const maxon::Char* what)
{
	iferr_scope;
	maxon::Id id;
	id.Init(maxon::String(what) + "_"_s + maxon::String(layout.id)) iferr_return;
	return id;
}

// Every packed picture with a Separate Color node behind it, whether a channel of it is used or not: the user can wire what is left.
maxon::Result<void> SetGraph::OpenPacked()
{
	iferr_scope;
	for (const TextureSetMap& map : _set.maps)
	{
		if (!map.packed)
			continue;
		const SetOutput picture = AddPicture(map, map.packed->id, maxon::String(map.packed->name)) iferr_return;
		const maxon::Id id = PackedId(*map.packed, "separate") iferr_return;
		PackedNodes packed;
		packed.picture = &map;
		packed.separate = AddNode(id, "ShaderNodeSeparateColor", maxon::String()) iferr_return;
		Wire(picture, packed.separate, "in.color") iferr_return;
		_packed.Append(std::move(packed)) iferr_return;
	}
	return maxon::OK;
}

// What gives @p map: a picture of its own, else a channel of a packed one. @p use: what is done with it, when it is a channel, for the console.
maxon::Result<SetOutput> SetGraph::Source(TEXTUREMAP map, const maxon::String& use)
{
	iferr_scope;
	if (const TextureSetMap* const own = _set.Find(map))
		return AddPicture(*own, PICTURE_IDS[maxon::Int(map)], GetTextureMapName(map));
	SetOutput output;
	maxon::Int channel = 0;
	const TextureSetMap* const holder = _set.FindPacked(map, channel);
	for (PackedNodes& packed : _packed)
	{
		if (packed.picture != holder)
			continue;
		packed.said[channel] = FormatString("@ @", GetChannelName(channel), use);
		output.node = packed.separate;
		output.port = CHANNEL_PORTS[channel];
		const maxon::Float power = holder->packed->powers[channel];
		if (power == 1.0)
			break;
		const maxon::Id id = PackedId(*holder->packed, "power") iferr_return;
		SetOutput curve;
		curve.node = AddNode(id, "ShaderNodeMath", FormatString("@ (Power @)", GetTextureMapName(map), power)) iferr_return;
		curve.port = "out.value";
		SetValue(curve.node, "prop.operation", maxon::Id("POWER")) iferr_return;
		SetValue(curve.node, "in.value_001", power) iferr_return;
		Wire(output, curve.node, "in.value") iferr_return;
		return curve;
	}
	return output;
}

// The console's line for each packed picture: every channel, used or not and why.
maxon::Result<void> SetGraph::TellPacked()
{
	iferr_scope;
	for (const PackedNodes& packed : _packed)
	{
		maxon::String line;
		for (maxon::Int i = 0; i < 3; ++i)
		{
			const TEXTUREMAP map = packed.picture->packed->channels[i];
			const maxon::String color = GetChannelName(i);
			maxon::String said = packed.said[i];
			if (said.IsEmpty())
			{
				maxon::Int channel = 0;
				const TextureSetMap* const own = _set.Find(map);
				const TextureSetMap* const holder = own ? own : _set.FindPacked(map, channel);
				if (map == TEXTUREMAP::NONE)
					said = color + " is not wired, since nobody says what it holds"_s;
				else if (holder == packed.picture)
					said = color + " holds the "_s + GetTextureMapName(map) + " once more"_s;
				else
					said = color + " ("_s + GetTextureMapName(map) + ") is not wired, since \""_s + holder->name + "\" gives it"_s;
			}
			line += (i > 0 ? "; "_s : maxon::String()) + said;
		}
		_notes.Append(FormatString("the packed picture \"@\" is split by a Separate Color node: ", packed.picture->name) + line + "."_s) iferr_return;
	}
	return maxon::OK;
}

// The normal @p map gives: NORMAL or COAT_NORMAL.
maxon::Result<SetOutput> SetGraph::Normal(TEXTUREMAP map)
{
	iferr_scope;
	const maxon::Bool coat = map == TEXTUREMAP::COAT_NORMAL;
	SetOutput color = Source(map, maxon::String()) iferr_return;
	if (_set.Find(map)->directX)
	{
		// The Normal Map node's "Mode" could say so from Blender 5.1 on; 5.0 would render the map as OpenGL's (and the console name it at each
		// render). The nodes give the same picture in every Blender.
		SetOutput part;
		part.node = Add(coat ? "coat_normal_separate" : "normal_separate", "ShaderNodeSeparateColor") iferr_return;
		Wire(color, part.node, "in.color") iferr_return;
		SetOutput flipped;
		flipped.node = Add(coat ? "coat_normal_flip" : "normal_flip", "ShaderNodeMath", "Flip Green (DirectX)"_s) iferr_return;
		flipped.port = "out.value";
		SetValue(flipped.node, "prop.operation", maxon::Id("SUBTRACT")) iferr_return;
		SetValue(flipped.node, "in.value", maxon::Float(1.0)) iferr_return;
		color.node = Add(coat ? "coat_normal_combine" : "normal_combine", "ShaderNodeCombineColor") iferr_return;
		part.port = "out.red";
		Wire(part, color.node, "in.red") iferr_return;
		part.port = "out.green";
		Wire(part, flipped.node, "in.value_001") iferr_return;
		Wire(flipped, color.node, "in.green") iferr_return;
		part.port = "out.blue";
		Wire(part, color.node, "in.blue") iferr_return;
	}
	SetOutput normal;
	normal.node = Add(coat ? "coat_normal_map" : "normal_map", "ShaderNodeNormalMap") iferr_return;
	normal.port = "out.normal";
	Wire(color, normal.node, "in.color") iferr_return;
	// A set's height and normal map show the same relief. Blender's "Original Base" is made for that ("for normal maps that match the
	// displacement map"); its default would add the one to the other. (New in 5.1: 5.0 renders without it and the console says so.)
	if (Has(TEXTUREMAP::HEIGHT) && (_options.height == HEIGHTUSE::BOTH || _options.height == HEIGHTUSE::DISPLACEMENT))
	{
		SetValue(normal.node, "prop.base", maxon::Id("ORIGINAL")) iferr_return;
	}
	return normal;
}

// Wires what gives @p map, when anything does, into an input of the Principled BSDF.
maxon::Result<void> SetGraph::Feed(TEXTUREMAP map, const maxon::Char* input)
{
	iferr_scope;
	if (!Has(map))
		return maxon::OK;
	const SetOutput source = Source(map, "is wired as "_s + GetTextureMapName(map)) iferr_return;
	return Wire(source, _principled, input);
}

// Base colour, ambient occlusion and opacity.
maxon::Result<void> SetGraph::Color()
{
	iferr_scope;
	SetOutput color;
	if (Has(TEXTUREMAP::COLOR))
	{
		color = Source(TEXTUREMAP::COLOR, maxon::String()) iferr_return;
		if (_set.Find(TEXTUREMAP::COLOR)->opacityInAlpha && !Has(TEXTUREMAP::OPACITY))
		{
			SetOutput alpha = color;
			alpha.port = "out.alpha";
			Wire(alpha, _principled, "in.alpha") iferr_return;
		}
		if (_set.Find(TEXTUREMAP::COLOR)->guessedLinear)
		{
			_notes.Append("its base colour is an .exr or .hdr, read as linear values; if it looks too bright, choose sRGB as the Color Space of its Image Texture node."_s) iferr_return;
		}
	}
	Feed(TEXTUREMAP::OPACITY, "in.alpha") iferr_return;
	if (Has(TEXTUREMAP::OCCLUSION))
	{
		const maxon::Bool multiplied = _options.multiplyOcclusion && color.IsValid();
		const SetOutput occlusion = Source(TEXTUREMAP::OCCLUSION, multiplied ? "is wired as Ambient Occlusion"_s : "(Ambient Occlusion) is not wired"_s) iferr_return;
		if (multiplied)
		{
			SetOutput mixed;
			mixed.node = Add("multiply_occlusion", "ShaderNodeMix", "Multiply Ambient Occlusion"_s) iferr_return;
			mixed.port = "out.result_color";
			SetValue(mixed.node, "prop.data_type", maxon::Id("RGBA")) iferr_return;
			SetValue(mixed.node, "prop.blend_type", maxon::Id("MULTIPLY")) iferr_return;
			SetValue(mixed.node, "in.factor_float", maxon::Float(1.0)) iferr_return;
			Wire(color, mixed.node, "in.a_color") iferr_return;
			Wire(occlusion, mixed.node, "in.b_color") iferr_return;
			color = mixed;
		}
		else
		{
			_notes.Append(_options.multiplyOcclusion ? "it has ambient occlusion and no base colour to multiply it into: it is not wired."_s : "its ambient occlusion is not wired, as chosen."_s) iferr_return;
		}
	}
	if (color.IsValid())
	{
		Wire(color, _principled, "in.base_color") iferr_return;
	}
	return maxon::OK;
}

// The rest of the Principled BSDF.
maxon::Result<void> SetGraph::Surface()
{
	iferr_scope;
	Feed(TEXTUREMAP::ROUGHNESS, "in.roughness") iferr_return;
	Feed(TEXTUREMAP::METALNESS, "in.metallic") iferr_return;
	if (Has(TEXTUREMAP::GLOSS))
	{
		const SetOutput gloss = Source(TEXTUREMAP::GLOSS, maxon::String()) iferr_return;
		SetOutput inverted;
		inverted.node = Add("invert_gloss", "ShaderNodeInvert") iferr_return;
		inverted.port = "out.color";
		Wire(gloss, inverted.node, "in.color") iferr_return;
		Wire(inverted, _principled, "in.roughness") iferr_return;
	}
	Feed(TEXTUREMAP::SPECULAR, "in.specular_ior_level") iferr_return;
	Feed(TEXTUREMAP::TRANSMISSION, "in.transmission_weight") iferr_return;
	Feed(TEXTUREMAP::COAT, "in.coat_weight") iferr_return;
	Feed(TEXTUREMAP::COAT_ROUGHNESS, "in.coat_roughness") iferr_return;
	Feed(TEXTUREMAP::EMISSION, "in.emission_color") iferr_return;
	if (Has(TEXTUREMAP::EMISSION))
	{
		SetValue(_principled, "in.emission_strength", maxon::Float(1.0)) iferr_return;
	}

	SetOutput normal;
	if (Has(TEXTUREMAP::NORMAL))
	{
		normal = Normal(TEXTUREMAP::NORMAL) iferr_return;
	}
	if (Has(TEXTUREMAP::BUMP))
	{
		const SetOutput picture = Source(TEXTUREMAP::BUMP, maxon::String()) iferr_return;
		SetOutput bump;
		bump.node = Add("bump_node", "ShaderNodeBump") iferr_return;
		bump.port = "out.normal";
		Wire(picture, bump.node, "in.height") iferr_return;
		if (normal.IsValid())
		{
			Wire(normal, bump.node, "in.normal") iferr_return;
		}
		normal = bump;
	}
	if (normal.IsValid())
	{
		Wire(normal, _principled, "in.normal") iferr_return;
	}
	if (Has(TEXTUREMAP::COAT_NORMAL))
	{
		const SetOutput coatNormal = Normal(TEXTUREMAP::COAT_NORMAL) iferr_return;
		Wire(coatNormal, _principled, "in.coat_normal") iferr_return;
	}

	for (const TEXTUREMAP map : { TEXTUREMAP::SUBSURFACE, TEXTUREMAP::SHEEN })
	{
		if (!Has(map))
			continue;
		Source(map, maxon::String()) iferr_return;
		_notes.Append(FormatString("its @ picture is there and not wired: choose a @ Weight of the Principled BSDF first.", GetTextureMapName(map).ToLower(), GetTextureMapName(map))) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> SetGraph::Height()
{
	iferr_scope;
	if (!Has(TEXTUREMAP::HEIGHT))
		return maxon::OK;
	const SetOutput picture = Source(TEXTUREMAP::HEIGHT, _options.height == HEIGHTUSE::UNWIRED ? "is wired as Height into a Displacement node that goes nowhere"_s : "is wired as Height"_s) iferr_return;
	SetOutput displacement;
	displacement.node = Add("displacement", "ShaderNodeDisplacement") iferr_return;
	displacement.port = "out.displacement";
	Wire(picture, displacement.node, "in.height") iferr_return;
	if (_options.height == HEIGHTUSE::UNWIRED)
	{
		_notes.Append("its height map is not wired, as chosen: wire the Displacement node into the Material Output to use it."_s) iferr_return;
		return maxon::OK;
	}
	// (The setting of the material: a new one starts at "Bump Only".)
	SetValue(_output, "prop.material_displacement_method", maxon::Id(METHODS[maxon::Int(_options.height)])) iferr_return;
	return Wire(displacement, _output, "in.displacement");
}

// ---- The graph -------------------------------------------------------------------------------------------------------

maxon::Result<void> SetGraph::Build(cinema::NodeMaterial* material)
{
	iferr_scope;
	const maxon::Id space(CYCLES_NODESPACE_ID);
	material->CreateEmptyGraph(space) iferr_return;
	_model = material->GetGraph(space) iferr_return;
	maxon::GraphTransaction transaction = _model.BeginTransaction() iferr_return;
	// (The ids of a new Cycles material's two nodes.)
	_output = Add("output", "ShaderNodeOutputMaterial") iferr_return;
	SetCyclesActiveOutput(_nodes[_output].node, true) iferr_return;
	SetOutput surface;
	_principled = Add("principled", "ShaderNodeBsdfPrincipled") iferr_return;
	surface.node = _principled;
	surface.port = "out.bsdf";
	Wire(surface, _output, "in.surface") iferr_return;
	SetOutput coordinates;
	coordinates.node = Add("texture_coordinate", "ShaderNodeTexCoord") iferr_return;
	coordinates.port = "out.uv";
	_mapping = Add("mapping", "ShaderNodeMapping") iferr_return;
	Wire(coordinates, _mapping, "in.vector") iferr_return;
	OpenPacked() iferr_return;
	Color() iferr_return;
	Surface() iferr_return;
	Height() iferr_return;
	TellPacked() iferr_return;
	Place() iferr_return;
	transaction.Commit() iferr_return;
	return maxon::OK;
}

maxon::Result<void> SetGraph::Place()
{
	iferr_scope;
	for (maxon::Int i = 0; i < _nodes.GetCount(); ++i)
	{
		const CyclesNode& definition = *_definitions[i];
		maxon::Int rows = 0;
		for (maxon::Int s = 0; s < definition.inputCount + definition.outputCount; ++s)
		{
			const CyclesSocket& socket = s < definition.inputCount ? definition.inputs[s] : definition.outputs[s - definition.inputCount];
			const maxon::Bool shown = IsCyclesSocketShown(_nodes[i].node, definition, socket) iferr_return;
			rows += shown ? 1 : 0;
		}
		_nodes[i].height = NODE_PLACE_HEADER + NODE_PLACE_PORT * maxon::Float(rows);
	}
	// What goes nowhere is placed as if it went into the output from far below, so that it stands under the Principled BSDF with its picture to the left.
	for (maxon::Int i = 0; i < _nodes.GetCount(); ++i)
	{
		maxon::Bool used = i == _output;
		for (const ColumnWire& wire : _wires)
			used = used || wire.from == i;
		if (used)
			continue;
		ColumnWire place;
		place.from = i;
		place.to = _output;
		place.toRow = 100;
		_wires.Append(place) iferr_return;
	}
	return PlaceNodesInColumns(_nodes, _wires, _output);
}

} // namespace

maxon::Result<cinema::BaseMaterial*> MakeSetMaterial(const TextureSet& set, const SetMaterialOptions& options, const cinema::BaseDocument* doc, maxon::BaseArray<maxon::String>& notes)
{
	iferr_scope;
	// (Only Cinema 4D's own material type carries a node graph.)
	cinema::BaseMaterial* material = cinema::BaseMaterial::Alloc(Mmaterial);
	if (!material)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	finally
	{
		cinema::BaseMaterial::Free(material);
	};
	material->SetName(set.name);
	SetGraph graph(set, options, doc, notes);
	graph.Build(static_cast<cinema::NodeMaterial*>(material)) iferr_return;
	cinema::BaseMaterial* const made = material;
	material = nullptr;
	return made;
}

} // namespace cyclesrender
