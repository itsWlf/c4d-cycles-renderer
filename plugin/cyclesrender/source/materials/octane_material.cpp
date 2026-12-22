// SPDX-License-Identifier: Apache-2.0
// Octane materials as Principled BSDFs (octane_material.h). Reading order: the layouts (which ids hold a channel in
// the Octane Material and in a Sub Material shader), the channel reader (how Octane combines a channel's colour,
// float, texture and mix, measured), then one builder for the Octane Material's types and one for Standard Surface,
// and at the end the dispatch. What each channel becomes, with the measurements, is in docs/reference/c4d-sdk.md,
// "Octane"; the shaders linked into the channels are octane_nodes.cpp's.

#include "c4d.h"

#include "../scene/octane_ids.h"
#include "../scene/parameters.h"
#include "material_export.h"
#include "octane_layers.h"
#include "octane_material.h"
#include "octane_nodes.h"
#include "octane_pins.h"

namespace cyclesrender
{

// The types of this file, in an unnamed namespace: two types of one name in two files would be taken for one by the linker.
namespace
{

//----------------------------------------------------------------------------------------
// The layouts
//----------------------------------------------------------------------------------------

// One channel: its colour (a vector, or in a Sub Material a number), float, texture link, mix and "use" switch; NOTOK
// where the layout has no such parameter. @p off: what the channel is with its switch off, a grey, where that is its default
// value (the Sub Material's: measured on its albedo, 0.7) rather than as if the channel were absent (the Octane Material's:
// measured, diffuse black); negative for the latter.
struct ChannelIds
{
	maxon::Int32 color;
	maxon::Int32 number;
	maxon::Int32 link;
	maxon::Int32 mix;
	maxon::Int32 use;
	maxon::Float64 off = -1.0;
};

// The Octane Material's channel set, under the ids of one layout.
struct OctaneLayout
{
	ChannelIds diffuse, specular, roughness, metallic, opacity, transmission, sheen, sheenRoughness, coating, coatingRoughness, film;
	maxon::Int32 index, filmIor, coatingIndex, anisotropy, anisotropyLink, anisotropyRotationLink, useAnisotropy;
	maxon::Int32 bumpLink, bumpHeight, useBump, normalLink, useNormal;
	maxon::Int32 transmissionType, brdfModel, diffuseBrdfModel, metallicMode;
	maxon::Int32 emission, useEmission, medium, useMedium, displacement, useDisplacement, roundEdges, useRoundEdges;
	maxon::Int32 sheenBump, sheenNormal, coatingBump, coatingNormal, coatingIndexLink, indexLink, inverseIorLink, reflectionLink, dispersion;
	maxon::Int32 matte, smooth, fakeShadows, affectAlpha, thinWall, priority;
};

// The Octane Material (description/OctaneMaterial.h). The metallic channel's switch (OCT_MAT_USE_SPECULAR_MAP) is left out:
// measured, it changes nothing.
const OctaneLayout OCTANE_MATERIAL_LAYOUT =
{
	{ OCTMAT_DIFFUSE_COLOR, OCTMAT_DIFFUSE_FLOAT, OCTMAT_DIFFUSE_LINK, OCTMAT_DIFFUSE_MIX, OCTMAT_USE_DIFFUSE },
	{ OCTMAT_SPECULAR_COLOR, OCTMAT_SPECULAR_FLOAT, OCTMAT_SPECULAR_LINK, OCTMAT_SPECULAR_MIX, OCTMAT_USE_SPECULAR },
	{ OCTMAT_ROUGHNESS_COLOR, OCTMAT_ROUGHNESS_FLOAT, OCTMAT_ROUGHNESS_LINK, OCTMAT_ROUGHNESS_MIX, OCTMAT_USE_ROUGHNESS },
	{ NOTOK, OCTMAT_METALLIC_FLOAT, OCTMAT_METALLIC_LINK, NOTOK, NOTOK },
	{ OCTMAT_OPACITY_COLOR, OCTMAT_OPACITY_FLOAT, OCTMAT_OPACITY_LINK, OCTMAT_OPACITY_MIX, OCTMAT_USE_OPACITY },
	{ OCTMAT_TRANSMISSION_COLOR, OCTMAT_TRANSMISSION_FLOAT, OCTMAT_TRANSMISSION_LINK, NOTOK, OCTMAT_USE_TRANSMISSION },
	{ NOTOK, OCTMAT_SHEEN_FLOAT, OCTMAT_SHEEN_LINK, NOTOK, OCTMAT_USE_SHEEN },
	{ NOTOK, OCTMAT_SHEEN_ROUGHNESS, OCTMAT_SHEEN_ROUGHNESS_LINK, NOTOK, NOTOK },
	{ NOTOK, OCTMAT_COATING_FLOAT, OCTMAT_COATING_LINK, NOTOK, OCTMAT_USE_COATING },
	{ NOTOK, OCTMAT_COATING_ROUGHNESS, OCTMAT_COATING_ROUGHNESS_LINK, NOTOK, NOTOK },
	{ OCTMAT_FILMWIDTH_COLOR, OCTMAT_FILMWIDTH_FLOAT, OCTMAT_FILMWIDTH_LINK, NOTOK, OCTMAT_USE_FILM },
	OCTMAT_INDEX, OCTMAT_FILMINDEX, OCTMAT_COATING_INDEX, OCTMAT_ANISOTROPY, OCTMAT_ANISOTROPY_LINK, OCTMAT_ANISOTROPY_ROTATION_LINK, OCTMAT_USE_ANISOTROPY,
	OCTMAT_BUMP_LINK, OCTMAT_BUMP_HEIGHT, OCTMAT_USE_BUMP, OCTMAT_NORMAL_LINK, OCTMAT_USE_NORMAL,
	OCTMAT_TRANSMISSION_TYPE, OCTMAT_BRDF_MODEL, OCTMAT_DIFFUSE_BRDF_MODEL, OCTMAT_METALLIC_MODE,
	OCTMAT_EMISSION, OCTMAT_USE_EMISSION, OCTMAT_MEDIUM, OCTMAT_USE_MEDIUM, OCTMAT_DISPLACEMENT, OCTMAT_USE_DISPLACEMENT, OCTMAT_ROUNDEDGE,
	OCTMAT_USE_ROUNDEDGES,
	OCTMAT_SHEEN_BUMP_LINK, OCTMAT_SHEEN_NORMAL_LINK, OCTMAT_COATING_BUMP_LINK, OCTMAT_COATING_NORMAL_LINK, OCTMAT_COATING_INDEX_LINK, OCTMAT_INDEX_LINK,
	OCTMAT_INVERSE_IOR_LINK, OCTMAT_REFLECTION_LINK, OCTMAT_DISPERSION,
	OCTMAT_MATTE, OCTMAT_SMOOTH, OCTMAT_FAKESHADOW, OCTMAT_AFFECT_ALPHA, OCTMAT_THIN_WALL, OCTMAT_PRIORITY
};

// The Octane Material part of a Sub Material shader (description/OctaneSubMaterial.h): a value and a link per channel, no
// float and no mix; the switches SUBMAT_USE_*. Reached through the Composite and Layered materials' slots
// (octane_layers.cpp); its transmission colour (1444) is in the container only, not in the description (dumped).
const OctaneLayout SUB_MATERIAL_LAYOUT =
{
	// Switched off, a channel is its default value (measured on the albedo: 0.7; the others' defaults taken likewise, untested).
	{ SUBMAT_DIFFUSE_VALUE, NOTOK, SUBMAT_DIFFUSE_LINK, NOTOK, SUBMAT_USE_DIFFUSE, 0.7 },
	{ SUBMAT_SPECULAR_VALUE, NOTOK, SUBMAT_SPECULAR_LINK, NOTOK, SUBMAT_USE_SPECULAR, 1.0 },
	{ SUBMAT_ROUGHNESS_VALUE, NOTOK, SUBMAT_ROUGHNESS_LINK, NOTOK, SUBMAT_USE_ROUGHNESS, 0.0 },
	{ SUBMAT_METALLIC_VALUE, NOTOK, SUBMAT_METALLIC_LINK, NOTOK, NOTOK },
	{ SUBMAT_OPACITY_VALUE, NOTOK, SUBMAT_OPACITY_LINK, NOTOK, SUBMAT_USE_OPACITY, 1.0 },
	// Its transmission is a link only: the colour in the container (1444) is not used (measured: a Specular Sub Material of 0.5 there
	// renders clear glass).
	{ NOTOK, NOTOK, SUBMAT_TRANSMISSION_LINK, NOTOK, SUBMAT_USE_TRANSMISSION, 0.0 },
	{ SUBMAT_SHEEN_VALUE, NOTOK, SUBMAT_SHEEN_LINK, NOTOK, SUBMAT_USE_SHEEN, 0.0 },
	{ SUBMAT_SHEEN_ROUGHNESS, NOTOK, SUBMAT_SHEEN_ROUGHNESS_LINK, NOTOK, NOTOK },
	{ SUBMAT_COATING_VALUE, NOTOK, SUBMAT_COATING_LINK, NOTOK, SUBMAT_USE_COATING, 0.0 },
	{ SUBMAT_COATING_ROUGHNESS, NOTOK, SUBMAT_COATING_ROUGHNESS_LINK, NOTOK, NOTOK },
	{ SUBMAT_FILMWIDTH_VALUE, NOTOK, SUBMAT_FILMWIDTH_LINK, NOTOK, SUBMAT_USE_FILM, 0.0 },
	SUBMAT_INDEX, SUBMAT_FILMINDEX, SUBMAT_COATING_INDEX, SUBMAT_ANISOTROPY, SUBMAT_ANISOTROPY_LINK, SUBMAT_ANISOTROPY_ROTATION_LINK, SUBMAT_USE_ANISOTROPY,
	SUBMAT_BUMP_LINK, SUBMAT_BUMP_HEIGHT, SUBMAT_USE_BUMP, SUBMAT_NORMAL_LINK, SUBMAT_USE_NORMAL,
	SUBMAT_TRANSMISSION_TYPE, SUBMAT_BRDF_MODEL, SUBMAT_DIFFUSE_BRDF_MODEL, SUBMAT_METALLIC_MODE,
	SUBMAT_EMISSION_LINK, SUBMAT_USE_EMISSION, SUBMAT_MEDIUM_LINK, SUBMAT_USE_MEDIUM, SUBMAT_DISPLACEMENT_LINK, NOTOK, SUBMAT_ROUNDEDGE_LINK,
	SUBMAT_USE_ROUNDEDGES,
	SUBMAT_SHEEN_BUMP_LINK, SUBMAT_SHEEN_NORMAL_LINK, SUBMAT_COATING_BUMP_LINK, SUBMAT_COATING_NORMAL_LINK, SUBMAT_COATING_INDEX_LINK, SUBMAT_INDEX_LINK,
	SUBMAT_INVERSE_IOR_LINK, SUBMAT_REFLECTION_LINK, SUBMAT_DISPERSION,
	SUBMAT_MATTE, SUBMAT_SMOOTH, SUBMAT_FAKESHADOW, SUBMAT_AFFECT_ALPHA, SUBMAT_THIN_WALL, SUBMAT_PRIORITY
};

//----------------------------------------------------------------------------------------
// The channel reader
//----------------------------------------------------------------------------------------

// What a channel gives: a constant (a colour; a number is its grey), or a texture's output, with the constant beside it
// as Blender's fallback.
struct Input
{
	cinema::Vector value;
	NodeOutput texture;

	maxon::Bool IsTextured() const { return texture.IsValid(); }
	maxon::Float64 Mean() const { return (value.x + value.y + value.z) / 3.0; }
	maxon::Float64 Largest() const { return maxon::Max(value.x, maxon::Max(value.y, value.z)); }
	static Input Of(maxon::Float64 number) { Input input; input.value = cinema::Vector(number); return input; }
};

class ChannelReader
{
public:
	ChannelReader(OctaneShaders& shaders, cinema::BaseList2D* node) : _shaders(shaders), _node(node) { }

	//----------------------------------------------------------------------------------------
	// A channel of the Octane Material's kind, as Octane combines it (measured against its render, 0.4.0):
	// - its switch off: as if the channel were absent (@p absent: the diffuse black, the specular none, the opacity 1);
	// - without a texture: the colour, or the float as a grey when the colour is black;
	// - with a texture: the colour mixed with it by the mix (1: the texture alone); the float does not count then.
	// @p colorData: a colour, brought into the render space (Octane's are linear Rec.709); else numbers.
	//----------------------------------------------------------------------------------------
	maxon::Result<Input> Channel(const ChannelIds& ids, maxon::Bool colorData, const maxon::Char* name, const cinema::Vector& absent)
	{
		iferr_scope;
		Input input;
		input.value = absent;
		if (ids.use != NOTOK && !GetBoolParameter(_node, ids.use, true))
		{
			if (ids.off >= 0.0)
				input.value = colorData ? _shaders.Color(cinema::Vector(ids.off)) : cinema::Vector(ids.off);
			return input;
		}
		const cinema::Vector color = ids.color != NOTOK ? Value(ids.color, cinema::Vector(0.0)) : cinema::Vector(0.0);
		const maxon::Float64 number = ids.number != NOTOK ? GetFloatParameter(_node, ids.number, 0.0) : 0.0;
		cinema::Vector plain = color;
		if (ids.color == NOTOK || (color == cinema::Vector(0.0) && ids.number != NOTOK))
			plain = cinema::Vector(number);
		input.value = colorData ? _shaders.Color(plain) : plain;
		if (ids.link == NOTOK)
			return input;
		cinema::BaseShader* const shader = Link(ids.link);
		if (!shader)
			return input;
		const NodeOutput texture = _shaders.Translate(shader, colorData, name) iferr_return;
		if (!texture.IsValid())
			return input;
		const maxon::Float64 mix = ids.mix != NOTOK ? GetFloatParameter(_node, ids.mix, 1.0) : 1.0;
		// With a texture the colour, not the float, is what the mix keeps (measured: colour black, float 0.5, mix 0.5 gives half
		// the texture).
		cinema::Vector under = ids.color != NOTOK ? color : cinema::Vector(number);
		if (colorData)
			under = _shaders.Color(under);
		if (mix >= 1.0)
		{
			input.texture = texture;
		}
		else if (mix > 0.0)
		{
			input.value = under;
			input.texture = _shaders.MixColor(mix, NodeOutput(), under, texture, cinema::Vector(0.0)) iferr_return;
		}
		else
		{
			input.value = under;
		}
		return input;
	}

	// A value with a link beside it, as Standard Surface stores an input: the linked shader, else the value (assumed: the link
	// replaces the value, unchecked).
	maxon::Result<Input> ValueLink(maxon::Int32 value, maxon::Int32 link, maxon::Bool colorData, const maxon::Char* name, const cinema::Vector& fallback)
	{
		iferr_scope;
		Input input;
		const cinema::Vector plain = Value(value, fallback);
		input.value = colorData ? _shaders.Color(plain) : plain;
		if (cinema::BaseShader* const shader = Link(link))
		{
			input.texture = _shaders.Translate(shader, colorData, name) iferr_return;
		}
		return input;
	}

	maxon::Float64 Number(maxon::Int32 id, maxon::Float64 fallback) const { return id == NOTOK ? fallback : GetFloatParameter(_node, id, fallback); }
	maxon::Int32 Integer(maxon::Int32 id, maxon::Int32 fallback) const { return id == NOTOK ? fallback : GetIntParameter(_node, id, fallback); }
	maxon::Bool Switch(maxon::Int32 id, maxon::Bool fallback) const { return id == NOTOK ? fallback : GetBoolParameter(_node, id, fallback); }
	cinema::BaseShader* Link(maxon::Int32 id) const { return id == NOTOK ? nullptr : GetShaderParameter(_node, id, _shaders.GetExporter().GetDocument()); }

	// Names a link that is not translated when something is linked (and its switch, if any, is on).
	void NameLink(maxon::Int32 id, maxon::Int32 use, const maxon::String& text) const
	{
		if (Link(id) && Switch(use, true))
			_shaders.NotTranslated(text);
	}

private:
	// A colour parameter, or a number as its grey (a Sub Material keeps most channels as numbers).
	cinema::Vector Value(maxon::Int32 id, const cinema::Vector& fallback) const
	{
		const cinema::GeData data = GetParameterData(_node, id);
		if (data.GetType() == cinema::DA_VECTOR)
			return data.GetVector();
		if (data.GetType() == cinema::DA_REAL)
			return cinema::Vector(data.GetFloat());
		if (data.GetType() == cinema::DA_LONG)
			return cinema::Vector(maxon::Float64(data.GetInt32()));
		return fallback;
	}

	OctaneShaders& _shaders;
	cinema::BaseList2D* _node;
};

} // namespace

//----------------------------------------------------------------------------------------
// Building blocks
//----------------------------------------------------------------------------------------

static maxon::Result<void> SetColor(NodeGraph& graph, maxon::Int node, const maxon::Char* socket, const Input& input)
{
	iferr_scope;
	graph.SetInput(node, socket, input.value);
	if (input.IsTextured())
	{
		graph.Link(input.texture, node, socket) iferr_return;
	}
	return maxon::OK;
}

// A number socket: the constant's mean (a grey's value), or the texture (Blender takes a colour's luminance), times @p factor.
static maxon::Result<void> SetNumber(OctaneShaders& shaders, maxon::Int node, const maxon::Char* socket, const Input& input, maxon::Float64 factor = 1.0)
{
	iferr_scope;
	NodeGraph& graph = shaders.GetGraph();
	graph.SetInput(node, socket, input.Mean() * factor);
	if (!input.IsTextured())
		return maxon::OK;
	NodeOutput value = input.texture;
	if (factor != 1.0)
	{
		value = shaders.Math("MULTIPLY", value, factor) iferr_return;
	}
	graph.Link(value, node, socket) iferr_return;
	return maxon::OK;
}

// Octane's roughness as the Principled BSDF's (measured, 0.4.0, white metal balls under a uniform white with a black floor,
// the vertical profile of each fitted against Principled balls at roughness steps of 0.05): with the BRDF model "Octane" (0, the
// default) a roughness r looks like the Principled BSDF's sqrt(r / 2) (0.05: 0.15, 0.1: 0.2, 0.2: 0.3, 0.3: 0.35, 0.5: 0.5,
// 0.7: 0.5 to 0.55); with "GGX" (2) like r itself (0.05 to 0.3 within a step); Beckmann (1) and Ward (3) are taken as GGX
// (untested). Standard Surface's roughness is the Principled BSDF's (measured likewise, 0.05 to 0.7).
static maxon::Result<Input> Roughness(OctaneShaders& shaders, const Input& roughness, maxon::Int32 model)
{
	iferr_scope;
	if (model != 0)
		return roughness;
	Input mapped;
	mapped.value = cinema::Vector(maxon::Sqrt(maxon::Max(0.0, roughness.Mean()) * 0.5));
	if (roughness.IsTextured())
	{
		const NodeOutput half = shaders.Math("MULTIPLY", roughness.texture, 0.5) iferr_return;
		mapped.texture = shaders.Math("SQRT", half, 0.0) iferr_return;
	}
	return mapped;
}

// What Octane's "Oren-Nayar" diffuse model (not the energy-preserving one) loses against a Lambertian surface, seen face on
// under a uniform white: 0.667 at roughness 1 and 0.826 at 0.5 (measured on Standard Surface, whose default it is),
// fitted by the Oren-Nayar term A = 1 - 0.5 s / (s + 0.33) with s = 0.66 r^2 (r 1: 0.667, 0.5: 0.833). Blender's diffuse
// roughness keeps the energy, so the base colour is darkened by it: a look-alike (Oren-Nayar is brighter towards the light
// at grazing angles, which this does not follow).
maxon::Float64 OctaneOrenNayarDarkening(maxon::Float64 roughness)
{
	const maxon::Float64 s = 0.66 * roughness * roughness;
	return 1.0 - 0.5 * s / (s + 0.33);
}

// A colour times a constant.
static maxon::Result<Input> Tinted(OctaneShaders& shaders, const Input& color, maxon::Float64 factor)
{
	iferr_scope;
	if (factor == 1.0)
		return color;
	Input result;
	result.value = color.value * factor;
	if (color.IsTextured())
	{
		const maxon::Int scale = shaders.GetGraph().Add("ShaderNodeVectorMath") iferr_return;
		shaders.GetGraph().SetProperty(scale, "operation", "SCALE"_s);
		shaders.GetGraph().Link(color.texture, scale, "Vector") iferr_return;
		shaders.GetGraph().SetInput(scale, "Scale", factor);
		result.texture = NodeOutput { scale, "Vector"_s };
	}
	return result;
}

// The specular channel as the Principled BSDF's Specular IOR Level and Tint: measured on a black Universal seen face on under a
// uniform white, the specular float scales the reflection (0.5: 0.0203 against 0.0400 at 1; 0: none), as Specular IOR Level 0.5 x
// specular does; a coloured specular tints it (1, 0.5, 0.25: 0.0466, 0.0233, 0.0116). So the level is half the largest
// component, the tint the colour over it. A texture sets the level by its grey.
static maxon::Result<void> SetSpecular(OctaneShaders& shaders, maxon::Int bsdf, const Input& specular, maxon::Float64 factor = 1.0)
{
	iferr_scope;
	NodeGraph& graph = shaders.GetGraph();
	if (specular.IsTextured())
	{
		const NodeOutput gray = shaders.Gray(specular.texture) iferr_return;
		const NodeOutput level = shaders.Math("MULTIPLY", gray, 0.5 * factor) iferr_return;
		graph.Link(level, bsdf, "Specular IOR Level") iferr_return;
		return maxon::OK;
	}
	const maxon::Float64 largest = specular.Largest();
	graph.SetInput(bsdf, "Specular IOR Level", 0.5 * largest * factor);
	if (largest > 0.0)
		graph.SetInput(bsdf, "Specular Tint", specular.value / largest);
	return maxon::OK;
}

// Bump and normal map as Blender's Bump and Normal Map nodes: the bump's height texture read as numbers, its height in metres
// as the Bump node's distance (measured: the height is in metres), the normal map in tangent space read as numbers (Octane reads normal maps at
// gamma 1, its manual says). Invalid when neither is there.
static maxon::Result<NodeOutput> BumpAndNormal(OctaneShaders& shaders, const ChannelReader& read, maxon::Int32 bumpLink, maxon::Int32 useBump,
	maxon::Int32 heightId, maxon::Int32 normalLink, maxon::Int32 useNormal)
{
	iferr_scope;
	NodeGraph& graph = shaders.GetGraph();
	NodeOutput normal;
	if (read.Switch(useNormal, true))
	{
		if (cinema::BaseShader* const shader = read.Link(normalLink))
		{
			const NodeOutput texture = shaders.Translate(shader, false, "Normal", true) iferr_return;
			if (texture.IsValid())
			{
				const maxon::Int node = graph.Add("ShaderNodeNormalMap") iferr_return;
				graph.SetProperty(node, "space", "TANGENT"_s);
				graph.SetInput(node, "Strength", 1.0);
				graph.Link(texture, node, "Color") iferr_return;
				normal = NodeOutput { node, "Normal"_s };
			}
		}
	}
	if (read.Switch(useBump, true))
	{
		if (cinema::BaseShader* const shader = read.Link(bumpLink))
		{
			const NodeOutput texture = shaders.Translate(shader, false, "Bump") iferr_return;
			if (texture.IsValid())
			{
				const maxon::Int node = graph.Add("ShaderNodeBump") iferr_return;
				graph.SetInput(node, "Strength", 1.0);
				graph.SetInput(node, "Distance", read.Number(heightId, 0.02));
				graph.Link(texture, node, "Height") iferr_return;
				if (normal.IsValid())
				{
					graph.Link(normal, node, "Normal") iferr_return;
				}
				normal = NodeOutput { node, "Normal"_s };
			}
		}
	}
	return normal;
}

maxon::Result<NodeOutput> OctaneBumpAndNormal(OctaneShaders& shaders, cinema::BaseList2D* node, maxon::Int32 bumpLink, maxon::Int32 heightId,
	maxon::Int32 normalLink)
{
	const ChannelReader read(shaders, node);
	return BumpAndNormal(shaders, read, bumpLink, NOTOK, heightId, normalLink, NOTOK);
}

// @p opaque and a transmitting BSDF mixed by @p weight (a constant, or a texture's grey): Blender's Principled BSDF has one colour
// for the diffuse and the transmission where Octane has two.
static maxon::Result<NodeOutput> MixTransmission(OctaneShaders& shaders, maxon::Int opaque, const NodeOutput& transmittingOut, const Input& weight)
{
	iferr_scope;
	NodeGraph& graph = shaders.GetGraph();
	const maxon::Int mix = graph.Add("ShaderNodeMixShader") iferr_return;
	graph.SetInput(mix, "Fac", maxon::Clamp01(weight.Largest()));
	if (weight.IsTextured())
	{
		const NodeOutput gray = shaders.Gray(weight.texture) iferr_return;
		graph.Link(gray, mix, "Fac") iferr_return;
	}
	graph.Link(NodeOutput { opaque, "BSDF"_s }, mix, 1) iferr_return;
	graph.Link(transmittingOut, mix, 2) iferr_return;
	return NodeOutput { mix, "Shader"_s };
}

// Octane's glass colour as the Principled BSDF's base colour: Octane tints at every crossing of the surface (measured under a uniform
// white: a plane of 0.5 lets 0.52 through, a ball of it 0.280), Blender by the square root of the base colour at each crossing (a
// ball of base 0.25 lets 0.279 through). So the base colour is the square of Octane's.
static maxon::Result<Input> GlassColor(OctaneShaders& shaders, const Input& color)
{
	iferr_scope;
	Input squared;
	squared.value = cinema::Vector(color.value.x * color.value.x, color.value.y * color.value.y, color.value.z * color.value.z);
	if (color.IsTextured())
	{
		const maxon::Int multiply = shaders.GetGraph().Add("ShaderNodeVectorMath") iferr_return;
		shaders.GetGraph().SetProperty(multiply, "operation", "MULTIPLY"_s);
		shaders.GetGraph().Link(color.texture, multiply, "Vector") iferr_return;
		shaders.GetGraph().Link(color.texture, multiply, "Vector_001") iferr_return;
		squared.texture = NodeOutput { multiply, "Vector"_s };
	}
	return squared;
}

// The largest of the three channels of @p color, in nodes.
static maxon::Result<NodeOutput> LargestChannel(NodeGraph& graph, const NodeOutput& color)
{
	iferr_scope;
	const maxon::Int separate = graph.Add("ShaderNodeSeparateXYZ") iferr_return;
	graph.Link(color, separate, "Vector") iferr_return;
	const maxon::Int first = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(first, "operation", "MAXIMUM"_s);
	graph.Link(NodeOutput { separate, "X"_s }, first, "Value") iferr_return;
	graph.Link(NodeOutput { separate, "Y"_s }, first, "Value_001") iferr_return;
	const maxon::Int second = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(second, "operation", "MAXIMUM"_s);
	graph.Link(NodeOutput { first, "Value"_s }, second, "Value") iferr_return;
	graph.Link(NodeOutput { separate, "Z"_s }, second, "Value_001") iferr_return;
	return NodeOutput { second, "Value"_s };
}

// A colour over its largest component (a grey is white), for the colour of what transmits, whose strength is the weight.
static cinema::Vector Normalised(const cinema::Vector& color)
{
	const maxon::Float64 largest = maxon::Max(color.x, maxon::Max(color.y, color.z));
	return largest > 0.0 ? color / largest : cinema::Vector(1.0);
}

// The emission linked into @p link (its switch @p use on) as octane_emission.cpp translates it; invalid without one.
static maxon::Result<OctaneEmission> ReadEmission(OctaneShaders& shaders, const ChannelReader& read, maxon::Int32 link, maxon::Int32 use)
{
	if (!read.Switch(use, true))
		return OctaneEmission();
	cinema::BaseShader* const shader = read.Link(link);
	if (!shader)
		return OctaneEmission();
	return shaders.Emission(shader);
}

// A Principled BSDF's emission: Octane's emission adds to the surface and is dimmed by its opacity like it (measured: opacity 0.5
// halves a blackbody's emission), which is what the Principled BSDF's own emission does.
static maxon::Result<void> SetEmission(NodeGraph& graph, maxon::Int bsdf, const OctaneEmission& emission)
{
	iferr_scope;
	if (!emission.valid)
		return maxon::OK;
	graph.SetInput(bsdf, "Emission Color", emission.color);
	if (emission.colorOut.IsValid())
	{
		graph.Link(emission.colorOut, bsdf, "Emission Color") iferr_return;
	}
	graph.SetInput(bsdf, "Emission Strength", emission.strength);
	if (emission.strengthOut.IsValid())
	{
		graph.Link(emission.strengthOut, bsdf, "Emission Strength") iferr_return;
	}
	return maxon::OK;
}

// The normal with the round edges linked into @p link (its switch @p use on) on top of @p normal (Round Edges as a Bevel node).
static maxon::Result<NodeOutput> WithRoundEdges(OctaneShaders& shaders, const ChannelReader& read, maxon::Int32 link, maxon::Int32 use, const NodeOutput& normal)
{
	iferr_scope;
	if (!read.Switch(use, true))
		return normal;
	cinema::BaseShader* const shader = read.Link(link);
	if (!shader)
		return normal;
	const NodeOutput rounded = shaders.RoundEdges(shader, normal) iferr_return;
	return rounded.IsValid() ? rounded : normal;
}

maxon::Result<OctaneSurfaceMedium> OctaneMediumOf(OctaneShaders& shaders, cinema::BaseList2D* node, cinema::BaseShader* medium, maxon::Bool transmits,
	maxon::Bool diffuseTransmission, maxon::Bool subsurface)
{
	iferr_scope;
	if (!medium || !transmits)
		return OctaneSurfaceMedium();
	OctaneSurfaceMedium read = shaders.SurfaceMedium(medium, diffuseTransmission, subsurface) iferr_return;
	if (read.volume.IsValid())
	{
		if (node == shaders.GetWorn())
		{
			shaders.SetVolume(read.volume);
			// Measured by hand: Eevee shows no volume through its refraction (a glass cube with an absorbing medium renders clear, against a
			// far light black); inside a transparent surface (a Null material) it does.
			if (shaders.GetExporter().IsEevee() && node->GetType() != OCTANE_NULL_MATERIAL)
				shaders.NotTranslated("its medium is not seen through the surface in Eevee (Eevee's refraction shows no volume behind it); Cycles shows it."_s);
		}
		else
		{
			// Blender has one volume per material: the one of the material an object wears.
			shaders.NotTranslated("the medium of a material inside another one (a Mix, Composite or Layered material's part) is not translated; only the worn material's is."_s);
			read.volume = NodeOutput();
		}
	}
	return read;
}

maxon::Result<void> OctaneDisplacementOf(OctaneShaders& shaders, cinema::BaseList2D* node, cinema::BaseShader* displacement)
{
	iferr_scope;
	if (!displacement)
		return maxon::OK;
	if (node != shaders.GetWorn())
	{
		// Octane takes the displacement of the material an object wears (as Blender takes its Material Output's).
		shaders.NotTranslated("the displacement of a material inside another one (a Mix, Composite or Layered material's part) is not translated; only the worn material's is."_s);
		return maxon::OK;
	}
	const OctaneDisplacement displaced = shaders.Displacement(displacement) iferr_return;
	if (displaced.displacement.IsValid())
		shaders.SetDisplacement(displaced.displacement);
	return maxon::OK;
}

// A Principled BSDF scattering below its surface as @p medium says, its colour times @p tint (a constant; white for none).
static maxon::Result<void> SetSubsurface(NodeGraph& graph, maxon::Int bsdf, const OctaneSurfaceMedium& medium, const cinema::Vector& tint)
{
	iferr_scope;
	graph.SetInput(bsdf, "Base Color", cinema::Vector(medium.color.x * tint.x, medium.color.y * tint.y, medium.color.z * tint.z));
	if (medium.colorOut.IsValid())
	{
		const maxon::Int multiply = graph.Add("ShaderNodeVectorMath") iferr_return;
		graph.SetProperty(multiply, "operation", "MULTIPLY"_s);
		graph.Link(medium.colorOut, multiply, "Vector") iferr_return;
		graph.SetInput(multiply, "Vector_001", tint);
		graph.Link(NodeOutput { multiply, "Vector"_s }, bsdf, "Base Color") iferr_return;
	}
	graph.SetInput(bsdf, "Subsurface Weight", 1.0);
	graph.SetInput(bsdf, "Subsurface Radius", medium.radius);
	graph.SetInput(bsdf, "Subsurface Scale", 1.0);
	// A backward anisotropy through a Math node: a value set on the socket itself is held to the range Blender's interface shows.
	const maxon::Int anisotropy = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(anisotropy, "operation", "ADD"_s);
	graph.SetInput(anisotropy, "Value", medium.anisotropy);
	graph.SetInput(anisotropy, "Value_001", 0.0);
	graph.Link(NodeOutput { anisotropy, "Value"_s }, bsdf, "Subsurface Anisotropy") iferr_return;
	graph.SetInput(bsdf, "Transmission Weight", 0.0);
	return maxon::OK;
}

//----------------------------------------------------------------------------------------
// The Octane Material's types
//----------------------------------------------------------------------------------------

// Names what of the Octane Material's channel set is not translated.
static void NameUntranslated(OctaneShaders& shaders, const ChannelReader& read, const OctaneLayout& layout, maxon::Int32 type)
{
	read.NameLink(layout.reflectionLink, NOTOK, "a texture in its Reflection channel is not translated."_s);
	read.NameLink(layout.sheenBump, NOTOK, "the sheen layer's own bump is not translated (Blender's sheen has none)."_s);
	read.NameLink(layout.sheenNormal, NOTOK, "the sheen layer's own normal map is not translated (Blender's sheen has none)."_s);
	read.NameLink(layout.coatingBump, NOTOK, "the coating's own bump is not translated."_s);
	read.NameLink(layout.coatingNormal, NOTOK, "the coating's own normal map is not translated."_s);
	read.NameLink(layout.coatingIndexLink, NOTOK, "a texture in the coating's IOR is not translated; its value is used."_s);
	read.NameLink(layout.indexLink, NOTOK, "a texture in its IOR is not translated; the IOR's value is used."_s);
	read.NameLink(layout.inverseIorLink, NOTOK, "its dielectric 1/IOR map is not translated; the IOR's value is used."_s);
	read.NameLink(layout.anisotropyLink, layout.useAnisotropy, "a texture in its anisotropy is not translated; the value is used."_s);
	read.NameLink(layout.anisotropyRotationLink, layout.useAnisotropy, "its anisotropy rotation is not translated."_s);
	if (read.Number(layout.dispersion, 0.0) > 0.0)
		shaders.NotTranslated("its dispersion is not translated."_s);
	if (read.Switch(layout.matte, false))
		shaders.NotTranslated("its \"Shadow catcher\" switch is not translated; it renders as a surface."_s);
	if (!read.Switch(layout.smooth, true))
		shaders.NotTranslated("\"Smooth\" off (flat shading) is not translated; the mesh's own shading is used."_s);
	if (read.Switch(layout.fakeShadows, false))
		shaders.NotTranslated("\"Fake shadows\" is not translated."_s);
	if (read.Switch(layout.affectAlpha, false))
		shaders.NotTranslated("\"Affect alpha\" is not translated."_s);
	if (read.Switch(layout.thinWall, false))
		shaders.NotTranslated("\"Thin wall\" is not translated; it refracts as a solid."_s);
	if (read.Integer(layout.priority, 0) != 0)
		shaders.NotTranslated("its dielectric priority is not translated."_s);
	const maxon::Int32 metallicMode = read.Integer(layout.metallicMode, 0);
	if (metallicMode != 0 && (type == OCTMAT_TYPE_METALLIC || type == OCTMAT_TYPE_UNIVERSAL))
		shaders.NotTranslated("its metallic reflection mode (IOR + color, RGB IOR) is not translated; the metal is read as \"Artistic\" (its colour)."_s);
}

static maxon::Result<NodeOutput> BuildOctaneTypes(OctaneShaders& shaders, cinema::BaseList2D* node, const OctaneLayout& layout, maxon::Int32 type)
{
	iferr_scope;
	NodeGraph& graph = shaders.GetGraph();
	ChannelReader read(shaders, node);
	if (type == OCTMAT_TYPE_TOON)
	{
		shaders.NotTranslated("the Toon type is not translated; it renders as Diffuse."_s);
		type = OCTMAT_TYPE_DIFFUSE;
	}
	if (type != OCTMAT_TYPE_DIFFUSE && type != OCTMAT_TYPE_GLOSSY && type != OCTMAT_TYPE_SPECULAR && type != OCTMAT_TYPE_METALLIC && type != OCTMAT_TYPE_UNIVERSAL)
	{
		shaders.NotTranslated(FormatString("its type (@) is not known; it renders as Universal.", type));
		type = OCTMAT_TYPE_UNIVERSAL;
	}
	const maxon::Bool glass = type == OCTMAT_TYPE_SPECULAR;
	const maxon::Bool diffuseOnly = type == OCTMAT_TYPE_DIFFUSE;

	// --- read
	const Input diffuse = read.Channel(layout.diffuse, true, "Diffuse", cinema::Vector(0.0)) iferr_return;
	const Input roughness = read.Channel(layout.roughness, false, "Roughness", cinema::Vector(0.0)) iferr_return;
	Input specular = Input::Of(0.0);
	if (!diffuseOnly)
	{
		specular = read.Channel(layout.specular, true, "Specular", cinema::Vector(0.0)) iferr_return;
	}
	const Input opacity = read.Channel(layout.opacity, false, "Opacity", cinema::Vector(1.0)) iferr_return;
	const maxon::Int32 model = read.Integer(layout.brdfModel, 0);
	const Input specularRoughness = Roughness(shaders, roughness, model) iferr_return;
	const maxon::Float64 ior = maxon::Max(1.0, read.Number(layout.index, 1.5));
	NodeOutput normal = BumpAndNormal(shaders, read, layout.bumpLink, layout.useBump, layout.bumpHeight, layout.normalLink, layout.useNormal) iferr_return;
	normal = WithRoundEdges(shaders, read, layout.roundEdges, layout.useRoundEdges, normal) iferr_return;
	const OctaneEmission emission = ReadEmission(shaders, read, layout.emission, layout.useEmission) iferr_return;
	NameUntranslated(shaders, read, layout, type);
	if (read.Switch(layout.useDisplacement, true))
	{
		OctaneDisplacementOf(shaders, node, read.Link(layout.displacement)) iferr_return;
	}

	// --- the transmission and the medium inside: Octane renders a medium only inside a surface that lets light in (measured: an
	// Absorption medium changes nothing in a Diffuse, Glossy, Metallic or untransmitting Universal material, and absorbs in a Specular
	// one and a Universal or Diffuse one with transmission, specular or diffuse); its switch off, none.
	Input transmission = Input::Of(0.0);
	maxon::Bool transmits = glass;
	if (glass)
	{
		// The Specular type is glass: its transmission colour tints what passes at each crossing (measured face on under a uniform white:
		// 0.5 renders 0.524 = 0.96 x 0.5 + 0.04; GlassColor), and a black one (the default) lets everything through, whatever the float
		// (measured: 1.0).
		transmission = read.Channel(layout.transmission, true, "Transmission", cinema::Vector(1.0)) iferr_return;
		// The colour itself is asked: the channel reader has put the float in a black one's place.
		const maxon::Bool black = layout.transmission.color != NOTOK && GetVectorParameter(node, layout.transmission.color, cinema::Vector(1.0)) == cinema::Vector(0.0);
		if (!transmission.IsTextured() && (black || transmission.value == cinema::Vector(0.0)))
			transmission.value = cinema::Vector(1.0);
	}
	else if (type == OCTMAT_TYPE_DIFFUSE || type == OCTMAT_TYPE_UNIVERSAL)
	{
		transmission = read.Channel(layout.transmission, true, "Transmission", cinema::Vector(0.0)) iferr_return;
		transmits = transmission.IsTextured() || transmission.Largest() > 0.0;
	}
	// How much of a Diffuse or Universal surface transmits is the largest component of the transmission's colour, and what transmits has
	// the colour over it (measured on constants); a texture is taken apart the same way, or it would count twice.
	Input strength = transmission;
	if (!glass && transmission.IsTextured())
	{
		strength.texture = LargestChannel(graph, transmission.texture) iferr_return;
		const maxon::Int over = graph.Add("ShaderNodeVectorMath") iferr_return;
		graph.SetProperty(over, "operation", "DIVIDE"_s);
		graph.Link(transmission.texture, over, "Vector") iferr_return;
		graph.Link(strength.texture, over, "Vector_001") iferr_return;
		transmission.texture = NodeOutput { over, "Vector"_s };
	}
	const maxon::Int32 transmissionKind = read.Integer(layout.transmissionType, 1);
	cinema::BaseShader* const mediumShader = read.Switch(layout.useMedium, true) ? read.Link(layout.medium) : nullptr;
	const OctaneSurfaceMedium medium = OctaneMediumOf(shaders, node, mediumShader, transmits, !glass && (transmissionKind == 1 || transmissionKind == 3)) iferr_return;
	if (medium.subsurface && transmission.IsTextured())
		shaders.NotTranslated("a texture in its transmission does not tint what scatters below the surface; the medium's own colour is used there."_s);
	// Where the surface transmits it is two BSDFs mixed, and the opacity counts for both: it is laid over the finished mix then.
	const maxon::Bool notOpaque = opacity.IsTextured() || opacity.Mean() < 1.0;
	const maxon::Bool cutOut = notOpaque && transmits && !glass;
	if (emission.valid && !emission.transparent && notOpaque)
		shaders.NotTranslated("\"Transparent emission\" off of its emission is not translated; its opacity dims the emission."_s);

	// --- the opaque surface (or the glass)
	const maxon::Int bsdf = graph.Add("ShaderNodeBsdfPrincipled") iferr_return;
	if (glass && medium.subsurface)
	{
		// Glass over a Random Walk: the surface scatters below itself (a look-alike), its transmission colour tinting it once.
		SetSubsurface(graph, bsdf, medium, transmission.IsTextured() ? cinema::Vector(1.0) : Normalised(transmission.value)) iferr_return;
		graph.SetInput(bsdf, "Metallic", 0.0);
	}
	else if (glass)
	{
		const Input tint = GlassColor(shaders, transmission) iferr_return;
		SetColor(graph, bsdf, "Base Color", tint) iferr_return;
		graph.SetInput(bsdf, "Transmission Weight", 1.0);
		graph.SetInput(bsdf, "Metallic", 0.0);
	}
	else
	{
		Input base = diffuse;
		if (diffuseOnly)
		{
			// The Diffuse type's roughness is the diffuse lobe's. Octane's own model keeps the energy (measured face on: 0.5 at roughness
			// 1, as at 0), Blender's Diffuse Roughness does not (0.83 of it at 1, 0.89 at 0.5), so it is left at 0; the "Oren-Nayar"
			// model darkens (OctaneOrenNayarDarkening).
			const maxon::Bool orenNayar = read.Integer(layout.diffuseBrdfModel, 0) == 2;
			if (orenNayar && roughness.IsTextured())
				shaders.NotTranslated("a texture in the roughness of the \"Oren-Nayar\" diffuse model is not translated; the diffuse colour is not darkened by it."_s);
			if (orenNayar && !roughness.IsTextured())
			{
				base = Tinted(shaders, base, OctaneOrenNayarDarkening(roughness.Mean())) iferr_return;
			}
		}
		SetColor(graph, bsdf, "Base Color", base) iferr_return;
		if (type == OCTMAT_TYPE_UNIVERSAL)
		{
			// Metallic mixes the dielectric and the metal linearly (measured: 0.5 of a 0.8, 0.5, 0.2 albedo gives the mean of both).
			const Input metallic = read.Channel(layout.metallic, false, "Metallic", cinema::Vector(0.0)) iferr_return;
			SetNumber(shaders, bsdf, "Metallic", metallic) iferr_return;
		}
		else
		{
			// A metal reflects its diffuse colour face on (measured: 0.8, 0.5, 0.2 renders exactly that).
			graph.SetInput(bsdf, "Metallic", type == OCTMAT_TYPE_METALLIC ? 1.0 : 0.0);
		}
	}
	SetSpecular(shaders, bsdf, specular) iferr_return;
	SetNumber(shaders, bsdf, "Roughness", diffuseOnly ? Input::Of(0.5) : specularRoughness) iferr_return;
	// IOR as the Principled BSDF's (measured: 2.5 reflects 0.1837 face on, ((n - 1) / (n + 1))^2).
	graph.SetInput(bsdf, "IOR", ior);

	if (!diffuseOnly)
	{
		// The layers, as far as the Principled BSDF has them (untested against Octane but for their face-on values: a coating of 1
		// over black reflects 0.0465, a sheen of 1 0.0011).
		const maxon::Float64 anisotropy = read.Switch(layout.useAnisotropy, true) ? read.Number(layout.anisotropy, 0.0) : 0.0;
		graph.SetInput(bsdf, "Anisotropic", maxon::Clamp01(maxon::Abs(anisotropy)));
		if (anisotropy < 0.0)
			graph.SetInput(bsdf, "Anisotropic Rotation", 0.25);
		const Input sheen = read.Channel(layout.sheen, false, "Sheen", cinema::Vector(0.0)) iferr_return;
		SetNumber(shaders, bsdf, "Sheen Weight", sheen) iferr_return;
		const Input sheenRoughness = read.Channel(layout.sheenRoughness, false, "Sheen roughness", cinema::Vector(0.2)) iferr_return;
		SetNumber(shaders, bsdf, "Sheen Roughness", sheenRoughness) iferr_return;
		const Input coating = read.Channel(layout.coating, false, "Coating", cinema::Vector(0.0)) iferr_return;
		SetNumber(shaders, bsdf, "Coat Weight", coating) iferr_return;
		const Input coatingRoughness = read.Channel(layout.coatingRoughness, false, "Coating roughness", cinema::Vector(0.0632)) iferr_return;
		const Input coatRoughness = Roughness(shaders, coatingRoughness, model) iferr_return;
		SetNumber(shaders, bsdf, "Coat Roughness", coatRoughness) iferr_return;
		graph.SetInput(bsdf, "Coat IOR", maxon::Max(1.0, read.Number(layout.coatingIndex, 1.5)));
		// Film width 0..1 read as micrometres (untested): Blender's thickness is in nanometres.
		const Input film = read.Channel(layout.film, false, "Film width", cinema::Vector(0.0)) iferr_return;
		SetNumber(shaders, bsdf, "Thin Film Thickness", film, 1000.0) iferr_return;
		graph.SetInput(bsdf, "Thin Film IOR", maxon::Max(1.0, read.Number(layout.filmIor, 1.45)));
	}

	// Opacity: the mean of its colour as alpha (measured: 0.5 over a uniform white lets half through).
	SetNumber(shaders, bsdf, "Alpha", cutOut ? Input::Of(1.0) : opacity) iferr_return;
	SetEmission(graph, bsdf, emission) iferr_return;
	if (normal.IsValid())
	{
		graph.Link(normal, bsdf, "Normal") iferr_return;
	}
	const NodeOutput opaqueOut { bsdf, "BSDF"_s };
	if (glass || type == OCTMAT_TYPE_GLOSSY || type == OCTMAT_TYPE_METALLIC)
		return opaqueOut;

	// --- transmission (Diffuse and Universal): a second BSDF mixed in by the transmission's strength
	if (!transmits)
		return opaqueOut;
	const maxon::Int32 kind = transmissionKind;
	if (kind == 2 || kind == 3)
		shaders.NotTranslated("its thin-wall transmission is not translated; it transmits as a solid."_s);
	maxon::Int transmitting = NOTOK;
	NodeOutput transmittingOut;
	if (medium.subsurface)
	{
		// A Random Walk (or a Scattering medium under a diffuse transmission) inside: what transmits scatters below the surface, a
		// look-alike, with the surface's reflection.
		transmitting = graph.Add("ShaderNodeBsdfPrincipled") iferr_return;
		transmittingOut = NodeOutput { transmitting, "BSDF"_s };
		SetSubsurface(graph, transmitting, medium, transmission.IsTextured() ? cinema::Vector(1.0) : Normalised(transmission.value)) iferr_return;
		SetSpecular(shaders, transmitting, specular) iferr_return;
		SetNumber(shaders, transmitting, "Roughness", diffuseOnly ? Input::Of(0.5) : specularRoughness) iferr_return;
		graph.SetInput(transmitting, "IOR", ior);
		if (normal.IsValid())
		{
			graph.Link(normal, transmitting, "Normal") iferr_return;
		}
		SetEmission(graph, transmitting, emission) iferr_return;
	}
	else if (kind == 1 || kind == 3)
	{
		// Diffuse transmission: a Translucent BSDF of the transmission's colour (measured: white lets everything through, 0.999).
		transmitting = graph.Add("ShaderNodeBsdfTranslucent") iferr_return;
		transmittingOut = NodeOutput { transmitting, "BSDF"_s };
		graph.SetInput(transmitting, "Color", Normalised(transmission.value));
		if (transmission.IsTextured())
		{
			graph.Link(transmission.texture, transmitting, "Color") iferr_return;
		}
		if (normal.IsValid())
		{
			graph.Link(normal, transmitting, "Normal") iferr_return;
		}
		if (emission.valid)
		{
			// The emission on both sides of the mix, so that it is whole whatever the transmission.
			const maxon::Int emit = graph.Add("ShaderNodeEmission") iferr_return;
			graph.SetInput(emit, "Color", emission.color);
			graph.SetInput(emit, "Strength", emission.strength);
			if (emission.colorOut.IsValid())
			{
				graph.Link(emission.colorOut, emit, "Color") iferr_return;
			}
			if (emission.strengthOut.IsValid())
			{
				graph.Link(emission.strengthOut, emit, "Strength") iferr_return;
			}
			const maxon::Int add = graph.Add("ShaderNodeAddShader") iferr_return;
			graph.Link(transmittingOut, add, maxon::Int(0)) iferr_return;
			graph.Link(NodeOutput { emit, "Emission"_s }, add, 1) iferr_return;
			transmittingOut = NodeOutput { add, "Shader"_s };
		}
	}
	else
	{
		// Specular transmission: glass of the transmission's colour with the surface's roughness and IOR.
		transmitting = graph.Add("ShaderNodeBsdfPrincipled") iferr_return;
		transmittingOut = NodeOutput { transmitting, "BSDF"_s };
		Input tint = transmission;
		tint.value = Normalised(transmission.value);
		tint = GlassColor(shaders, tint) iferr_return;
		SetColor(graph, transmitting, "Base Color", tint) iferr_return;
		graph.SetInput(transmitting, "Transmission Weight", 1.0);
		SetNumber(shaders, transmitting, "Roughness", specularRoughness) iferr_return;
		graph.SetInput(transmitting, "IOR", ior);
		if (normal.IsValid())
		{
			graph.Link(normal, transmitting, "Normal") iferr_return;
		}
		// The emission on both sides of the mix, so that it is whole whatever the transmission.
		SetEmission(graph, transmitting, emission) iferr_return;
	}
	const NodeOutput mixed = MixTransmission(shaders, bsdf, transmittingOut, strength) iferr_return;
	if (!cutOut)
		return mixed;
	const maxon::Int transparent = graph.Add("ShaderNodeBsdfTransparent") iferr_return;
	graph.SetInput(transparent, "Color", cinema::Vector(1.0));
	PinInput amount;
	amount.value = opacity.value;
	amount.texture = opacity.texture;
	return MixShaders(shaders, NodeOutput { transparent, "BSDF"_s }, mixed, amount);
}

//----------------------------------------------------------------------------------------
// Standard Surface
//----------------------------------------------------------------------------------------

// Standard Surface (Autodesk's names, as Redshift's Standard Material, redshift_material.cpp), measured face on under a uniform
// white: base colour x weight as the colour (a metal too: 0.8, 0.5, 0.2 at weight 0.8 renders 0.64, 0.4, 0.16), the specular
// weight x 0.5 as Specular IOR Level and its colour as the tint, roughness as it is (measured), IOR, metalness; its default
// diffuse model is "Oren-Nayar" (OctaneOrenNayarDarkening). Its "use" switches (the Base and Specular layer's measured) change nothing.
static maxon::Result<NodeOutput> BuildStandardSurface(OctaneShaders& shaders, cinema::BaseList2D* node)
{
	iferr_scope;
	NodeGraph& graph = shaders.GetGraph();
	ChannelReader read(shaders, node);

	Input base = read.ValueLink(STDMAT_BASE_COLOR, STDMAT_BASE_COLOR_LINK, true, "Base color", cinema::Vector(1.0)) iferr_return;
	const Input weight = read.ValueLink(STDMAT_BASE_WEIGHT, STDMAT_BASE_WEIGHT_LINK, false, "Base weight", cinema::Vector(0.8)) iferr_return;
	const Input diffuseRoughness = read.ValueLink(STDMAT_DIFFUSE_ROUGHNESS, STDMAT_DIFFUSE_ROUGHNESS_LINK, false, "Diffuse roughness", cinema::Vector(1.0)) iferr_return;
	const Input metalness = read.ValueLink(STDMAT_METALNESS, STDMAT_METALNESS_LINK, false, "Metalness", cinema::Vector(0.0)) iferr_return;
	const Input specularWeight = read.ValueLink(STDMAT_SPECULAR_WEIGHT, STDMAT_SPECULAR_WEIGHT_LINK, false, "Specular weight", cinema::Vector(1.0)) iferr_return;
	const Input specularColor = read.ValueLink(STDMAT_SPECULAR_COLOR, STDMAT_SPECULAR_COLOR_LINK, true, "Specular color", cinema::Vector(1.0)) iferr_return;
	const Input roughness = read.ValueLink(STDMAT_SPECULAR_ROUGHNESS, STDMAT_SPECULAR_ROUGHNESS_LINK, false, "Specular roughness", cinema::Vector(0.2)) iferr_return;
	const Input transmissionWeight = read.ValueLink(STDMAT_TRANSMISSION_WEIGHT, STDMAT_TRANSMISSION_WEIGHT_LINK, false, "Transmission weight", cinema::Vector(0.0)) iferr_return;
	const Input transmissionColor = read.ValueLink(STDMAT_TRANSMISSION_COLOR, STDMAT_TRANSMISSION_COLOR_LINK, true, "Transmission color", cinema::Vector(1.0)) iferr_return;
	const Input subsurface = read.ValueLink(STDMAT_SUBSURFACE_WEIGHT, STDMAT_SUBSURFACE_WEIGHT_LINK, false, "Subsurface weight", cinema::Vector(0.0)) iferr_return;
	const Input subsurfaceColor = read.ValueLink(STDMAT_SUBSURFACE_COLOR, STDMAT_SUBSURFACE_COLOR_LINK, true, "Subsurface color", cinema::Vector(1.0)) iferr_return;
	const Input coat = read.ValueLink(STDMAT_COATING_WEIGHT, STDMAT_COATING_WEIGHT_LINK, false, "Coating weight", cinema::Vector(0.0)) iferr_return;
	const Input coatColor = read.ValueLink(STDMAT_COATING_COLOR, STDMAT_COATING_COLOR_LINK, true, "Coating color", cinema::Vector(1.0)) iferr_return;
	const Input coatRoughness = read.ValueLink(STDMAT_COATING_ROUGHNESS, STDMAT_COATING_ROUGHNESS_LINK, false, "Coating roughness", cinema::Vector(0.1)) iferr_return;
	const Input sheen = read.ValueLink(STDMAT_SHEEN_WEIGHT, STDMAT_SHEEN_WEIGHT_LINK, false, "Sheen weight", cinema::Vector(0.0)) iferr_return;
	const Input sheenColor = read.ValueLink(STDMAT_SHEEN_COLOR, STDMAT_SHEEN_COLOR_LINK, true, "Sheen color", cinema::Vector(1.0)) iferr_return;
	const Input sheenRoughness = read.ValueLink(STDMAT_SHEEN_ROUGHNESS, STDMAT_SHEEN_ROUGHNESS_LINK, false, "Sheen roughness", cinema::Vector(0.3)) iferr_return;
	const Input emission = read.ValueLink(STDMAT_EMISSION_WEIGHT, STDMAT_EMISSION_WEIGHT_LINK, false, "Emission weight", cinema::Vector(0.0)) iferr_return;
	const Input emissionColor = read.ValueLink(STDMAT_EMISSION_COLOR, STDMAT_EMISSION_COLOR_LINK, true, "Emission color", cinema::Vector(1.0)) iferr_return;
	const Input film = read.ValueLink(STDMAT_FILM_THICKNESS, STDMAT_FILM_THICKNESS_LINK, false, "Film thickness", cinema::Vector(0.0)) iferr_return;
	const Input opacity = read.ValueLink(STDMAT_OPACITY, STDMAT_OPACITY_LINK, false, "Opacity", cinema::Vector(1.0)) iferr_return;
	NodeOutput normal = BumpAndNormal(shaders, read, STDMAT_BUMP_LINK, NOTOK, STDMAT_BUMP_HEIGHT, STDMAT_NORMAL_LINK, NOTOK) iferr_return;
	normal = WithRoundEdges(shaders, read, STDMAT_ROUNDEDGE_LINK, NOTOK, normal) iferr_return;

	// --- what is not translated
	if (read.Number(STDMAT_TRANSMISSION_DEPTH, 0.0) > 0.0)
		shaders.NotTranslated("the transmission depth is not translated; the transmission colour tints the surface, whatever the thickness."_s);
	if (GetVectorParameter(node, STDMAT_TRANSMISSION_SCATTER, cinema::Vector(0.0)) != cinema::Vector(0.0))
		shaders.NotTranslated("the transmission's scatter is not translated."_s);
	if (read.Number(STDMAT_TRANSMISSION_ABBE, 0.0) > 0.0)
		shaders.NotTranslated("dispersion is not translated."_s);
	if (read.Number(STDMAT_TRANSMISSION_EXTRA_ROUGHNESS, 0.0) != 0.0)
		shaders.NotTranslated("the transmission's extra roughness is not translated."_s);
	if (read.Integer(STDMAT_TRANSMISSION_PRIORITY, 0) != 0)
		shaders.NotTranslated("its dielectric priority is not translated."_s);
	if (read.Switch(STDMAT_THIN_WALL, false))
		shaders.NotTranslated("\"Thin wall\" is not translated; it refracts as a solid."_s);
	if (!read.Switch(STDMAT_SMOOTH, true))
		shaders.NotTranslated("\"Smooth\" off (flat shading) is not translated; the mesh's own shading is used."_s);
	if (read.Number(STDMAT_COATING_ANISOTROPY, 0.0) != 0.0)
		shaders.NotTranslated("the coating's anisotropy is not translated."_s);
	read.NameLink(STDMAT_EMISSION_NODE, NOTOK, "its emission node (a Blackbody or Texture Emission) is not translated yet; its emission weight and colour are."_s);
	OctaneDisplacementOf(shaders, node, read.Link(STDMAT_DISPLACEMENT_LINK)) iferr_return;
	read.NameLink(STDMAT_COATING_BUMP_LINK, NOTOK, "the coating's own bump is not translated."_s);
	read.NameLink(STDMAT_COATING_NORMAL_LINK, NOTOK, "the coating's own normal map is not translated."_s);
	read.NameLink(STDMAT_SPECULAR_IOR_LINK, NOTOK, "a texture in the specular IOR is not translated; its value is used."_s);
	read.NameLink(STDMAT_SPECULAR_ANISOTROPY_LINK, NOTOK, "a texture in the anisotropy is not translated; its value is used."_s);
	read.NameLink(STDMAT_SPECULAR_ROTATION_LINK, NOTOK, "a texture in the anisotropy's rotation is not translated; its value is used."_s);

	// --- the colour: base x weight, darkened as Octane's Oren-Nayar diffuse is, mixed towards the subsurface colour
	if (weight.IsTextured())
	{
		const maxon::Int multiply = graph.Add("ShaderNodeMix") iferr_return;
		graph.SetProperty(multiply, "data_type", "RGBA"_s);
		graph.SetProperty(multiply, "blend_type", "MULTIPLY"_s);
		graph.SetInput(multiply, "Factor_Float", 1.0);
		SetColor(graph, multiply, "A_Color", base) iferr_return;
		graph.Link(weight.texture, multiply, "B_Color") iferr_return;
		base.texture = NodeOutput { multiply, "Result_Color"_s };
	}
	else
	{
		base = Tinted(shaders, base, weight.Mean()) iferr_return;
	}
	const maxon::Bool orenNayar = read.Integer(STDMAT_DIFFUSE_BRDF_MODEL, 2) == 2 && (metalness.IsTextured() || metalness.Mean() < 1.0);
	if (orenNayar && diffuseRoughness.IsTextured())
		shaders.NotTranslated("a texture in the diffuse roughness of the \"Oren-Nayar\" model is not translated; the base colour is not darkened by it."_s);
	if (orenNayar && !diffuseRoughness.IsTextured())
	{
		// The darkening is the diffuse's; a metal's colour is its reflection (measured undarkened) and is mixed by metalness below.
		const maxon::Float64 darkening = OctaneOrenNayarDarkening(maxon::Clamp01(diffuseRoughness.Mean()));
		if (metalness.IsTextured() && darkening < 1.0)
		{
			const NodeOutput kept = KeptWithMetal(shaders, metalness.texture, darkening) iferr_return;
			base.texture = TimesOutput(graph, base.texture, base.value, kept) iferr_return;
		}
		else
		{
			base = Tinted(shaders, base, 1.0 - (1.0 - darkening) * (1.0 - metalness.Mean())) iferr_return;
		}
	}
	if (subsurface.IsTextured() || subsurface.Mean() > 0.0)
	{
		const NodeOutput mixed = shaders.MixColor(maxon::Clamp01(subsurface.Mean()), base.texture, base.value, subsurfaceColor.texture, subsurfaceColor.value,
			subsurface.texture) iferr_return;
		base.value = base.value + (subsurfaceColor.value - base.value) * maxon::Clamp01(subsurface.Mean());
		base.texture = mixed;
	}

	auto principled = [&](maxon::Bool transmitting) -> maxon::Result<maxon::Int>
	{
		iferr_scope;
		const maxon::Int bsdf = graph.Add("ShaderNodeBsdfPrincipled") iferr_return;
		if (transmitting)
		{
			SetColor(graph, bsdf, "Base Color", transmissionColor) iferr_return;
			graph.SetInput(bsdf, "Transmission Weight", 1.0);
		}
		else
		{
			SetColor(graph, bsdf, "Base Color", base) iferr_return;
			// Blender's Diffuse Roughness stays 0: it darkens (0.83 of a Lambertian surface face on at 1, measured) where Octane's
			// Lambertian and energy-preserving models do not; the Oren-Nayar model is the darkening above.
			SetNumber(shaders, bsdf, "Metallic", metalness) iferr_return;
			SetNumber(shaders, bsdf, "Subsurface Weight", subsurface) iferr_return;
			graph.SetInput(bsdf, "Subsurface Radius", GetVectorParameter(node, STDMAT_SUBSURFACE_RADIUS, cinema::Vector(1.0)));
			// Octane's scale taken in metres, Blender's unit (untested).
			graph.SetInput(bsdf, "Subsurface Scale", read.Number(STDMAT_SUBSURFACE_SCALE, 1.0));
			graph.SetInput(bsdf, "Subsurface Anisotropy", maxon::Clamp01(read.Number(STDMAT_SUBSURFACE_ANISOTROPY, 0.0)));
		}
		SetNumber(shaders, bsdf, "Specular IOR Level", specularWeight, 0.5) iferr_return;
		SetColor(graph, bsdf, "Specular Tint", specularColor) iferr_return;
		SetNumber(shaders, bsdf, "Roughness", roughness) iferr_return;
		graph.SetInput(bsdf, "IOR", maxon::Max(1.0, read.Number(STDMAT_SPECULAR_IOR, 1.5)));
		const maxon::Float64 anisotropy = read.Number(STDMAT_SPECULAR_ANISOTROPY, 0.0);
		graph.SetInput(bsdf, "Anisotropic", maxon::Clamp01(maxon::Abs(anisotropy)));
		// Autodesk's rotation 0..1 is half a turn, Blender's a whole one (untested).
		graph.SetInput(bsdf, "Anisotropic Rotation", read.Number(STDMAT_SPECULAR_ROTATION, 0.0) * 0.5 + (anisotropy < 0.0 ? 0.25 : 0.0));
		SetNumber(shaders, bsdf, "Coat Weight", coat) iferr_return;
		SetColor(graph, bsdf, "Coat Tint", coatColor) iferr_return;
		SetNumber(shaders, bsdf, "Coat Roughness", coatRoughness) iferr_return;
		graph.SetInput(bsdf, "Coat IOR", maxon::Max(1.0, read.Number(STDMAT_COATING_IOR, 1.5)));
		SetNumber(shaders, bsdf, "Sheen Weight", sheen) iferr_return;
		SetColor(graph, bsdf, "Sheen Tint", sheenColor) iferr_return;
		SetNumber(shaders, bsdf, "Sheen Roughness", sheenRoughness) iferr_return;
		// Emission weight x colour as Blender's strength and colour (measured: weight 0.5 of (0.8, 0.4, 0.2) renders (0.4, 0.2, 0.1)
		// seen face on).
		SetColor(graph, bsdf, "Emission Color", emissionColor) iferr_return;
		SetNumber(shaders, bsdf, "Emission Strength", emission) iferr_return;
		SetNumber(shaders, bsdf, "Thin Film Thickness", film) iferr_return;   // nanometres in both (the range is 0..2000; unchecked)
		graph.SetInput(bsdf, "Thin Film IOR", maxon::Max(1.0, read.Number(STDMAT_FILM_IOR, 1.45)));
		SetNumber(shaders, bsdf, "Alpha", opacity) iferr_return;
		if (normal.IsValid())
		{
			graph.Link(normal, bsdf, "Normal") iferr_return;
		}
		return bsdf;
	};

	const maxon::Int opaque = principled(false) iferr_return;
	if (!transmissionWeight.IsTextured() && transmissionWeight.Mean() <= 0.0)
		return NodeOutput { opaque, "BSDF"_s };
	// The Principled BSDF has one colour for diffuse and transmission where Standard Surface has two: two BSDFs mixed by the weight.
	const maxon::Int glass = principled(true) iferr_return;
	return MixTransmission(shaders, opaque, NodeOutput { glass, "BSDF"_s }, transmissionWeight);
}

//----------------------------------------------------------------------------------------
// The dispatch
//----------------------------------------------------------------------------------------

maxon::Bool IsOctaneMaterial(const cinema::BaseMaterial* material)
{
	if (!material)
		return false;
	const maxon::Int32 type = material->GetType();
	if (type == OCTANE_MATERIAL || type == OCTANE_STANDARD_SURFACE)
		return true;
	for (const maxon::Int32 id : OCTANE_OTHER_MATERIALS)
	{
		if (id == type)
			return true;
	}
	return false;
}

// The surface of one channel set before its own Material Layer.
static maxon::Result<NodeOutput> BuildChannelSet(OctaneShaders& shaders, cinema::BaseList2D* node)
{
	const maxon::Int32 kind = node->GetType();
	if (kind == OCTANE_MATERIAL)
		return BuildOctaneTypes(shaders, node, OCTANE_MATERIAL_LAYOUT, GetIntParameter(node, OCTMAT_TYPE, OCTMAT_TYPE_DIFFUSE));
	if (kind == OCTANE_STANDARD_SURFACE)
		return BuildStandardSurface(shaders, node);
	if (kind == OCTANE_SUB_MATERIAL)
	{
		// SUBMAT_MAT1_TYPE: 1 Diffuse, 2 Glossy, 4 Specular, 8 Metallic, 16 Toon, 32 Universal, 64 Standard Surface (whose ids are
		// Standard Surface's own).
		const maxon::Int32 type = GetIntParameter(node, SUBMAT_TYPE, 32);
		if (type != 1 && type != 2 && type != 4 && type != 8 && type != 16 && type != 32 && type != 64)
			shaders.NotTranslated(FormatString("the type of a Sub Material (@) is not known; it renders as Universal.", type));
		switch (type)
		{
			case 1: return BuildOctaneTypes(shaders, node, SUB_MATERIAL_LAYOUT, OCTMAT_TYPE_DIFFUSE);
			case 2: return BuildOctaneTypes(shaders, node, SUB_MATERIAL_LAYOUT, OCTMAT_TYPE_GLOSSY);
			case 4: return BuildOctaneTypes(shaders, node, SUB_MATERIAL_LAYOUT, OCTMAT_TYPE_SPECULAR);
			case 8: return BuildOctaneTypes(shaders, node, SUB_MATERIAL_LAYOUT, OCTMAT_TYPE_METALLIC);
			case 16: return BuildOctaneTypes(shaders, node, SUB_MATERIAL_LAYOUT, OCTMAT_TYPE_TOON);
			case 64: return BuildStandardSurface(shaders, node);
			default: return BuildOctaneTypes(shaders, node, SUB_MATERIAL_LAYOUT, OCTMAT_TYPE_UNIVERSAL);
		}
	}
	return NodeOutput();
}

maxon::Result<NodeOutput> BuildOctaneChannels(OctaneShaders& shaders, cinema::BaseList2D* node)
{
	iferr_scope;
	if (!node)
		return NodeOutput();
	const NodeOutput surface = BuildChannelSet(shaders, node) iferr_return;
	if (!surface.IsValid())
		return surface;
	// Its own "Material layer": the Octane Material's (OCT_MAT_MATERIAL_LAYER, its switch measured: off, the layer counts not) and the
	// Sub Material's (whatever its type, with its switch), Standard Surface's (its switches change nothing measured: taken as on).
	const maxon::Int32 kind = node->GetType();
	maxon::Int32 link = STDMAT_MATERIAL_LAYER;
	maxon::Int32 use = NOTOK;
	if (kind == OCTANE_MATERIAL)
	{
		link = OCTMAT_MATERIAL_LAYER;
		use = OCTMAT_USE_MATERIAL_LAYER;
	}
	else if (kind == OCTANE_SUB_MATERIAL)
	{
		link = SUBMAT_MATERIAL_LAYER;
		use = SUBMAT_USE_MATERIAL_LAYER;
	}
	if (use != NOTOK && !GetBoolParameter(node, use, false))
		return surface;
	cinema::BaseShader* const layer = GetShaderParameter(node, link, shaders.GetExporter().GetDocument());
	if (!layer)
		return surface;
	return ApplyOctaneMaterialLayer(shaders, layer, surface);
}

maxon::Result<maxon::Bool> BuildOctaneSurface(MaterialExporter& exporter, NodeGraph& graph, cinema::BaseMaterial* material, NodeOutput& surface,
	NodeOutput& volume, NodeOutput& displacement)
{
	iferr_scope;
	if (!IsOctaneMaterial(material))
		return false;
	OctaneShaders shaders(exporter, graph, material);
	const OctaneShaders::Visit visit(shaders, material);   // so that a material inside it that holds it is a loop
	surface = BuildOctaneMaterialSurface(shaders, material, 0) iferr_return;
	volume = shaders.GetVolume();
	displacement = shaders.GetDisplacement();
	return surface.IsValid();
}

} // namespace cyclesrender
