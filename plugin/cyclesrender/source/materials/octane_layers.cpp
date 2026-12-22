// SPDX-License-Identifier: Apache-2.0
// Octane's materials made of parts (octane_layers.h). Reading order: small helpers (a factor, Octane's default material, mixing
// two surfaces), the Material Layer and its types, a slot's part, the Mix, Composite and Layered materials, the small material
// types, and at the end the dispatch over every Octane material type. The measurements behind each rule are in
// docs/reference/c4d-sdk.md, "Octane".

#include "c4d.h"

#include "../scene/octane_ids.h"
#include "../scene/parameters.h"
#include "material_export.h"
#include "octane_layers.h"
#include "octane_material.h"
#include "octane_materialx.h"
#include "octane_nodes.h"
#include "octane_surfaces.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
// Helpers
//----------------------------------------------------------------------------------------

namespace
{
// A number Octane reads as a factor: a float, or the texture linked beside it, which replaces the float (measured on the Mix
// material's amount and the Composite's mask).
struct Factor
{
	maxon::Float64 value = 1.0;
	NodeOutput out;   ///< the texture's number, or invalid

	maxon::Bool IsTextured() const { return out.IsValid(); }
};
}

// The factor of @p node's float @p valueId and link @p linkId. A colour texture counts by its red channel (measured: a Mix
// material's amount and a Composite's mask of (0.6, 0.2, 0.1) mix by 0.6, of (0.1, 0.3, 0.6) by 0.1; not the luminance).
static maxon::Result<Factor> ReadFactor(OctaneShaders& shaders, cinema::BaseList2D* node, maxon::Int32 valueId, maxon::Int32 linkId,
	maxon::Float64 fallback, const maxon::Char* channel)
{
	iferr_scope;
	Factor factor;
	factor.value = GetFloatParameter(node, valueId, fallback);
	cinema::BaseShader* const shader = GetShaderParameter(node, linkId, shaders.GetExporter().GetDocument());
	if (!shader)
		return factor;
	const NodeOutput texture = shaders.Translate(shader, false, channel) iferr_return;
	if (!texture.IsValid())
		return factor;
	NodeGraph& graph = shaders.GetGraph();
	const maxon::Int separate = graph.Add("ShaderNodeSeparateColor") iferr_return;
	graph.Link(texture, separate, "Color") iferr_return;
	factor.out = NodeOutput { separate, "Red"_s };
	return factor;
}

// (1 - f) @p below + f @p over, Blender's Mix Shader; the nodes are spared where f is a constant 0 or 1.
static maxon::Result<NodeOutput> Over(NodeGraph& graph, const NodeOutput& below, const NodeOutput& over, const Factor& factor)
{
	iferr_scope;
	if (!factor.IsTextured() && factor.value <= 0.0)
		return below;
	if (!factor.IsTextured() && factor.value >= 1.0)
		return over;
	const maxon::Int mix = graph.Add("ShaderNodeMixShader") iferr_return;
	graph.SetInput(mix, "Fac", maxon::Clamp01(factor.value));
	if (factor.IsTextured())
	{
		graph.Link(factor.out, mix, "Fac") iferr_return;
	}
	graph.Link(below, mix, 1) iferr_return;
	graph.Link(over, mix, 2) iferr_return;
	return NodeOutput { mix, "Shader"_s };
}

maxon::Result<NodeOutput> OctaneDefaultSurface(OctaneShaders& shaders)
{
	iferr_scope;
	const maxon::Int diffuse = shaders.GetGraph().Add("ShaderNodeBsdfDiffuse") iferr_return;
	shaders.GetGraph().SetInput(diffuse, "Color", shaders.Color(cinema::Vector(0.7)));
	return NodeOutput { diffuse, "BSDF"_s };
}

static maxon::Result<NodeOutput> Transparent(NodeGraph& graph)
{
	iferr_scope;
	const maxon::Int transparent = graph.Add("ShaderNodeBsdfTransparent") iferr_return;
	graph.SetInput(transparent, "Color", cinema::Vector(1.0));
	return NodeOutput { transparent, "BSDF"_s };
}

// A colour of a Material Layer: its vector (or a number as its grey), the texture beside it replacing it.
static maxon::Result<void> SetLayerColor(OctaneShaders& shaders, cinema::BaseShader* layer, maxon::Int node, const maxon::Char* socket,
	maxon::Int32 valueId, maxon::Int32 linkId, const cinema::Vector& fallback, const maxon::Char* channel, maxon::Float64 factor = 1.0)
{
	iferr_scope;
	NodeGraph& graph = shaders.GetGraph();
	const cinema::GeData data = GetParameterData(layer, valueId);
	cinema::Vector value = fallback;
	if (data.GetType() == cinema::DA_VECTOR)
		value = data.GetVector();
	else if (data.GetType() == cinema::DA_REAL)
		value = cinema::Vector(data.GetFloat());
	graph.SetInput(node, socket, shaders.Color(value) * factor);
	if (cinema::BaseShader* const shader = GetShaderParameter(layer, linkId, shaders.GetExporter().GetDocument()))
	{
		NodeOutput texture = shaders.Translate(shader, true, channel) iferr_return;
		if (texture.IsValid() && factor != 1.0)
		{
			const maxon::Int scale = graph.Add("ShaderNodeVectorMath") iferr_return;
			graph.SetProperty(scale, "operation", "SCALE"_s);
			graph.Link(texture, scale, "Vector") iferr_return;
			graph.SetInput(scale, "Scale", factor);
			texture = NodeOutput { scale, "Vector"_s };
		}
		if (texture.IsValid())
		{
			graph.Link(texture, node, socket) iferr_return;
		}
	}
	return maxon::OK;
}

// A Material Layer's specular roughness as the Principled BSDF's (the rule of octane_material.cpp, Roughness(), measured on the
// Octane Material: with the BRDF model "Octane" (0) r looks like sqrt(r / 2), with the others like r).
static maxon::Result<void> SetLayerRoughness(OctaneShaders& shaders, cinema::BaseShader* layer, maxon::Int node, const maxon::Char* socket)
{
	iferr_scope;
	NodeGraph& graph = shaders.GetGraph();
	const maxon::Bool octane = GetIntParameter(layer, LAYER_BRDF, 0) == 0;
	const maxon::Float64 roughness = maxon::Max(0.0, GetFloatParameter(layer, LAYER_ROUGHNESS, 0.0));
	graph.SetInput(node, socket, octane ? maxon::Sqrt(roughness * 0.5) : roughness);
	if (cinema::BaseShader* const shader = GetShaderParameter(layer, LAYER_ROUGHNESS_LINK, shaders.GetExporter().GetDocument()))
	{
		const NodeOutput texture = shaders.Translate(shader, false, "Roughness") iferr_return;
		if (texture.IsValid())
		{
			NodeOutput value = shaders.Gray(texture) iferr_return;
			if (octane)
			{
				value = shaders.Math("MULTIPLY", value, 0.5) iferr_return;
				value = shaders.Math("SQRT", value, 0.0) iferr_return;
			}
			graph.Link(value, node, socket) iferr_return;
		}
	}
	return maxon::OK;
}

// Names what of a Material Layer is linked but not translated.
static void NameLayerLink(OctaneShaders& shaders, cinema::BaseShader* layer, maxon::Int32 id, const maxon::String& text)
{
	if (GetShaderParameter(layer, id, shaders.GetExporter().GetDocument()))
		shaders.NotTranslated(text);
}

//----------------------------------------------------------------------------------------
// The Material Layer
//----------------------------------------------------------------------------------------

maxon::Result<NodeOutput> ApplyOctaneMaterialLayer(OctaneShaders& shaders, cinema::BaseShader* layer, const NodeOutput& base, maxon::Int depth)
{
	iferr_scope;
	if (!layer || !base.IsValid())
		return base;
	if (layer->GetType() != OCTANE_MATERIAL_LAYER)
	{
		shaders.NotTranslated(FormatString("a \"@\" where a Material Layer belongs is ignored, as Octane ignores it.", layer->GetTypeName()));
		return base;
	}
	if (depth > OCTANE_MATERIAL_DEPTH)
	{
		shaders.NotTranslated("its layer groups are nested too deeply; the deeper layers are left out."_s);
		return base;
	}
	const OctaneShaders::Visit visit(shaders, layer);
	if (visit.IsLoop())
	{
		shaders.NotTranslated(FormatString("its layer groups form a loop at \"@\"; the link that closes the loop is left out.", layer->GetName()));
		return base;
	}
	if (visit.IsSpent())
	{
		shaders.NameSpent();
		return base;
	}
	if (!GetBoolParameter(layer, LAYER_ENABLED, true))
		return base;
	NodeGraph& graph = shaders.GetGraph();
	cinema::BaseDocument* const doc = shaders.GetExporter().GetDocument();
	const maxon::Int32 type = GetIntParameter(layer, LAYER_TYPE, LAYER_TYPE_GROUP);

	// A group: its layers in order, each over the one before (measured: two layers in a group as two in the Layered material's slots;
	// the group's own opacity changed nothing).
	if (type == LAYER_TYPE_GROUP)
	{
		NodeOutput result = base;
		for (maxon::Int32 i = 0; i < 8; ++i)
		{
			if (cinema::BaseShader* const child = GetShaderParameter(layer, LAYER_GROUP_FIRST + i, doc))
			{
				result = ApplyOctaneMaterialLayer(shaders, child, result, depth + 1) iferr_return;
			}
		}
		return result;
	}

	// The layer's opacity: how much of it lies over the base (measured: 0.5 mixes half; its "Layer weight" changed nothing).
	Factor opacity = ReadFactor(shaders, layer, LAYER_OPACITY, LAYER_OPACITY_LINK, 1.0, "Layer opacity") iferr_return;
	const NodeOutput normal = OctaneBumpAndNormal(shaders, layer, LAYER_BUMP_LINK, LAYER_BUMP_HEIGHT, LAYER_NORMAL_LINK) iferr_return;
	if (GetBoolParameter(layer, LAYER_RETRO_REFLECTIVE, false))
		shaders.NotTranslated("a Material Layer's \"Retro-reflective\" is not translated."_s);

	switch (type)
	{
		case LAYER_TYPE_DIFFUSE:
		{
			// A diffuse surface over the base (measured: a blue layer of opacity 1 hides a red base, its specular included; the
			// "Oren-Nayar" model darkens as the Octane Material's: 0.667 at roughness 1).
			const maxon::Int diffuse = graph.Add("ShaderNodeBsdfDiffuse") iferr_return;
			maxon::Float64 darkening = 1.0;
			if (GetIntParameter(layer, LAYER_BRDF, 0) == 2)
				darkening = OctaneOrenNayarDarkening(maxon::Clamp01(GetFloatParameter(layer, LAYER_ROUGHNESS, 0.0)));
			SetLayerColor(shaders, layer, diffuse, "Color", LAYER_DIFFUSE, LAYER_DIFFUSE_LINK, cinema::Vector(0.7), "Diffuse layer", darkening) iferr_return;
			if (normal.IsValid())
			{
				graph.Link(normal, diffuse, "Normal") iferr_return;
			}
			NameLayerLink(shaders, layer, LAYER_TRANSMISSION_LINK, "a diffuse layer's transmission is not translated."_s);
			return Over(graph, base, NodeOutput { diffuse, "BSDF"_s }, opacity);
		}
		case LAYER_TYPE_METALLIC:
		{
			// A metal of its specular colour over the base (measured face on: 0.9 renders 0.9, (0.2, 0.5, 0.9) that colour; opacity 0.5
			// half of it over a red base).
			const maxon::Int metal = graph.Add("ShaderNodeBsdfPrincipled") iferr_return;
			graph.SetInput(metal, "Metallic", 1.0);
			SetLayerColor(shaders, layer, metal, "Base Color", LAYER_SPECULAR, LAYER_SPECULAR_LINK, cinema::Vector(1.0), "Metallic layer") iferr_return;
			SetLayerRoughness(shaders, layer, metal, "Roughness") iferr_return;
			const maxon::Float64 anisotropy = GetFloatParameter(layer, LAYER_ANISOTROPY, 0.0);
			graph.SetInput(metal, "Anisotropic", maxon::Clamp01(maxon::Abs(anisotropy)));
			if (anisotropy < 0.0)
				graph.SetInput(metal, "Anisotropic Rotation", 0.25);
			// "Film width (um)" in micrometres (its label), Blender's thickness in nanometres.
			graph.SetInput(metal, "Thin Film Thickness", maxon::Max(0.0, GetFloatParameter(layer, LAYER_FILM, 0.0)) * 1000.0);
			graph.SetInput(metal, "Thin Film IOR", maxon::Max(1.0, GetFloatParameter(layer, LAYER_FILM_IOR, 1.45)));
			if (normal.IsValid())
			{
				graph.Link(normal, metal, "Normal") iferr_return;
			}
			if (GetIntParameter(layer, LAYER_METALLIC_MODE, 0) != 0)
				shaders.NotTranslated("a metallic layer's reflection mode (IOR + color, RGB IOR) is not translated; the metal is read as \"Artistic\" (its colour)."_s);
			NameLayerLink(shaders, layer, LAYER_ANISOTROPY_LINK, "a texture in a layer's anisotropy is not translated; its value is used."_s);
			NameLayerLink(shaders, layer, LAYER_ROTATION_LINK, "a layer's anisotropy rotation is not translated."_s);
			NameLayerLink(shaders, layer, LAYER_FILM_LINK, "a texture in a layer's film width is not translated; its value is used."_s);
			return Over(graph, base, NodeOutput { metal, "BSDF"_s }, opacity);
		}
		case LAYER_TYPE_SPECULAR:
		{
			// A coating: the reflection of its colour weighted by the Fresnel term of its IOR, the base by the rest (measured face on:
			// over black 0.04 at IOR 1.5 and 0.1837 at 2.5, as ((n - 1) / (n + 1))^2; over a red of 0.8 0.808 = 0.04 + 0.96 x 0.8; its
			// colour scales the reflection; opacity 0.5 halves it).
			const maxon::Int glossy = graph.Add("ShaderNodeBsdfAnisotropic") iferr_return;
			graph.SetProperty(glossy, "distribution", "MULTI_GGX"_s);
			SetLayerColor(shaders, layer, glossy, "Color", LAYER_SPECULAR, LAYER_SPECULAR_LINK, cinema::Vector(1.0), "Specular layer") iferr_return;
			SetLayerRoughness(shaders, layer, glossy, "Roughness") iferr_return;
			graph.SetInput(glossy, "Anisotropy", maxon::ClampValue(GetFloatParameter(layer, LAYER_ANISOTROPY, 0.0), maxon::Float64(-1.0), maxon::Float64(1.0)));
			const maxon::Int fresnel = graph.Add("ShaderNodeFresnel") iferr_return;
			graph.SetInput(fresnel, "IOR", maxon::Max(1.0, GetFloatParameter(layer, LAYER_IOR, 1.5)));
			if (normal.IsValid())
			{
				graph.Link(normal, glossy, "Normal") iferr_return;
				graph.Link(normal, fresnel, "Normal") iferr_return;
			}
			if (!opacity.IsTextured() && opacity.value <= 0.0)
				return base;
			// The weight of the coating's reflection: Fresnel times the opacity.
			Factor weight;
			weight.out = NodeOutput { fresnel, "Fac"_s };
			if (opacity.IsTextured())
			{
				const maxon::Int multiply = graph.Add("ShaderNodeMath") iferr_return;
				graph.SetProperty(multiply, "operation", "MULTIPLY"_s);
				graph.Link(weight.out, multiply, "Value") iferr_return;
				graph.Link(opacity.out, multiply, "Value_001") iferr_return;
				weight.out = NodeOutput { multiply, "Value"_s };
			}
			else if (opacity.value < 1.0)
			{
				weight.out = shaders.Math("MULTIPLY", weight.out, maxon::Clamp01(opacity.value)) iferr_return;
			}
			if (GetFloatParameter(layer, LAYER_FILM, 0.0) > 0.0)
				shaders.NotTranslated("a specular layer's thin film is not translated."_s);
			if (GetFloatParameter(layer, LAYER_DISPERSION, 0.0) > 0.0)
				shaders.NotTranslated("a specular layer's dispersion is not translated."_s);
			if (GetBoolParameter(layer, LAYER_THIN, false))
				shaders.NotTranslated("a specular layer's \"Thin layer\" is not translated."_s);
			NameLayerLink(shaders, layer, LAYER_TRANSMISSION_LINK, "a specular layer's transmission colour is not translated; what passes it is not tinted."_s);
			NameLayerLink(shaders, layer, LAYER_IOR_LINK, "a texture in a specular layer's IOR is not translated; its value is used."_s);
			NameLayerLink(shaders, layer, LAYER_ANISOTROPY_LINK, "a texture in a layer's anisotropy is not translated; its value is used."_s);
			NameLayerLink(shaders, layer, LAYER_ROTATION_LINK, "a layer's anisotropy rotation is not translated."_s);
			return Over(graph, base, NodeOutput { glossy, "BSDF"_s }, weight);
		}
		case LAYER_TYPE_SHEEN:
		{
			// A sheen added over the base (a look-alike: Blender's Sheen BSDF added by the opacity; face on Octane's dims a red base to
			// 0.971 of it and adds nearly nothing over black, 0.0001). Eevee renders the Sheen BSDF as a white diffuse (measured: a red
			// base of 0.8 rendered 1.79): left out there.
			if (shaders.GetExporter().IsEevee())
			{
				shaders.NotTranslated("its sheen layer is left out in Eevee, which renders Blender's Sheen BSDF as a white diffuse."_s);
				return base;
			}
			const maxon::Int sheen = graph.Add("ShaderNodeBsdfSheen") iferr_return;
			graph.SetProperty(sheen, "distribution", "MICROFIBER"_s);
			SetLayerColor(shaders, layer, sheen, "Color", LAYER_SHEEN, LAYER_SHEEN_LINK, cinema::Vector(1.0), "Sheen layer") iferr_return;
			graph.SetInput(sheen, "Roughness", maxon::Clamp01(GetFloatParameter(layer, LAYER_SHEEN_ROUGHNESS, 0.2)));
			if (cinema::BaseShader* const shader = GetShaderParameter(layer, LAYER_SHEEN_ROUGHNESS_LINK, doc))
			{
				const NodeOutput texture = shaders.Translate(shader, false, "Sheen roughness") iferr_return;
				if (texture.IsValid())
				{
					const NodeOutput gray = shaders.Gray(texture) iferr_return;
					graph.Link(gray, sheen, "Roughness") iferr_return;
				}
			}
			if (normal.IsValid())
			{
				graph.Link(normal, sheen, "Normal") iferr_return;
			}
			if (GetIntParameter(layer, LAYER_SHEEN_BRDF, 10) != 10)
				shaders.NotTranslated("a sheen layer's \"Fuzz\" BRDF is not translated; it renders as \"Sheen\"."_s);
			shaders.NotTranslated("its sheen layer is a look-alike (Blender's Sheen BSDF added over the layers below)."_s);
			const maxon::Int add = graph.Add("ShaderNodeAddShader") iferr_return;
			graph.Link(base, add, maxon::Int(0)) iferr_return;
			graph.Link(NodeOutput { sheen, "BSDF"_s }, add, 1) iferr_return;
			return Over(graph, base, NodeOutput { add, "Shader"_s }, opacity);
		}
		default:
			shaders.NotTranslated(FormatString("a Material Layer of type @ is not translated; the layers below show as they are.", type));
			return base;
	}
}

//----------------------------------------------------------------------------------------
// The parts
//----------------------------------------------------------------------------------------

// A material linked from a Mix material's slot or a Material Link: its own surface, its console lines named after it.
static maxon::Result<NodeOutput> PartMaterial(OctaneShaders& shaders, cinema::BaseMaterial* part, maxon::Int depth, const maxon::Char* slot)
{
	iferr_scope;
	if (!part)
		return OctaneDefaultSurface(shaders);
	if (depth > OCTANE_MATERIAL_DEPTH)
	{
		shaders.NotTranslated(FormatString("its materials are nested more than @ deep; \"@\" renders in Octane's default grey.", OCTANE_MATERIAL_DEPTH,
			part->GetName()));
		return OctaneDefaultSurface(shaders);
	}
	if (!IsOctaneMaterial(part))
	{
		shaders.NotTranslated(FormatString("@ is \"@\", a material of type \"@\", which an Octane material cannot hold; it renders in Octane's default grey.",
			maxon::String(slot), part->GetName(), part->GetTypeName()));
		return OctaneDefaultSurface(shaders);
	}
	const OctaneShaders::Visit visit(shaders, part);
	if (visit.IsLoop())
	{
		shaders.NotTranslated(FormatString("its materials form a loop at \"@\", which holds itself; there it renders in Octane's default grey.", part->GetName()));
		return OctaneDefaultSurface(shaders);
	}
	if (visit.IsSpent())
	{
		shaders.NameSpent();
		return OctaneDefaultSurface(shaders);
	}
	OctaneShaders own(shaders.GetExporter(), shaders.GetGraph(), part);
	own.SetWorn(shaders.GetWorn());   // its volume and displacement are not the Material Output's
	own.ShareWork(shaders);
	return BuildOctaneMaterialSurface(own, part, depth);
}

// What a Composite's or a Layered material's slot holds: a Sub Material, a Material Link (measured: a Composite renders the material
// it links); anything else transparent, named (measured for a RefShader and an Octane Material). Invalid for an empty slot. @p depth is
// the holding material's: only the material a link leads to is one deeper (PartMaterial).
static maxon::Result<NodeOutput> PartShader(OctaneShaders& shaders, cinema::BaseList2D* part, maxon::Int depth, const maxon::String& slot)
{
	iferr_scope;
	if (!part)
		return NodeOutput();
	cinema::BaseDocument* const doc = shaders.GetExporter().GetDocument();
	const maxon::Int32 type = part->GetType();
	if (type == OCTANE_SUB_MATERIAL)
		return BuildOctaneChannels(shaders, part);
	if (type == OCTANE_MATERIAL_LINK)
	{
		const cinema::BaseList2D* const linked = GetParameterData(part, MATERIAL_LINK_LINK).GetLink(doc);
		if (!linked || !linked->IsInstanceOf(Mbase))
		{
			shaders.NotTranslated(FormatString("the Material Link in @ links no material; it is left out.", slot));
			return NodeOutput();
		}
		return PartMaterial(shaders, static_cast<cinema::BaseMaterial*>(const_cast<cinema::BaseList2D*>(linked)), depth + 1, "a Material Link");
	}
	// A RefShader to a Sub Material and an Octane Material linked straight into a slot (Octane's slots list both among what they take)
	// render as nothing in Octane (measured in a Composite's second slot at a mask of 0.5: what lies behind shows through half); any
	// other kind is taken to do the same.
	shaders.NotTranslated(FormatString("@ holds a \"@\", which renders as nothing in Octane; it is transparent here too.", slot, part->GetTypeName()));
	return Transparent(shaders.GetGraph());
}

//----------------------------------------------------------------------------------------
// Mix, Composite, Layered
//----------------------------------------------------------------------------------------

static maxon::Result<NodeOutput> BuildMix(OctaneShaders& shaders, cinema::BaseMaterial* material, maxon::Int depth)
{
	iferr_scope;
	cinema::BaseDocument* const doc = shaders.GetExporter().GetDocument();
	const auto linked = [&shaders, doc, material](maxon::Int32 id, const maxon::Char* slot) -> cinema::BaseMaterial*
	{
		const cinema::GeData data = GetParameterData(material, id);
		const cinema::BaseList2D* const link = data.GetType() == cinema::DA_ALIASLINK ? data.GetLink(doc) : nullptr;
		if (link && !link->IsInstanceOf(Mbase))
			shaders.NotTranslated(FormatString("@ holds a \"@\", which is no material; it renders in Octane's default grey.", maxon::String(slot), link->GetTypeName()));
		return link && link->IsInstanceOf(Mbase) ? static_cast<cinema::BaseMaterial*>(const_cast<cinema::BaseList2D*>(link)) : nullptr;
	};
	// Measured: amount 1 renders Material1, 0 Material2, 0.25 a quarter of Material1; nested Mix materials mix linearly; an empty slot
	// is Octane's default grey (0.7).
	const NodeOutput first = PartMaterial(shaders, linked(MIXMAT_MATERIAL1, "Material1"), depth + 1, "Material1") iferr_return;
	const NodeOutput second = PartMaterial(shaders, linked(MIXMAT_MATERIAL2, "Material2"), depth + 1, "Material2") iferr_return;
	const Factor amount = ReadFactor(shaders, material, MIXMAT_AMOUNT, MIXMAT_AMOUNT_LINK, 0.5, "Amount") iferr_return;
	OctaneDisplacementOf(shaders, material, GetShaderParameter(material, MIXMAT_DISPLACEMENT, doc)) iferr_return;
	return Over(shaders.GetGraph(), second, first, amount);
}

static maxon::Result<NodeOutput> BuildComposite(OctaneShaders& shaders, cinema::BaseMaterial* material, maxon::Int depth)
{
	iferr_scope;
	cinema::BaseDocument* const doc = shaders.GetExporter().GetDocument();
	const maxon::Int32 count = maxon::ClampValue(GetIntParameter(material, COMPOSITE_COUNT, 2), maxon::Int32(1), COMPOSITE_SLOTS);
	NodeOutput result;
	for (maxon::Int32 i = 0; i < count; ++i)
	{
		// Measured on two and three slots: the first enabled slot is the base whatever its mask; each later one lies over the result by
		// its mask ((1 - m) below + m slot); a slot switched off counts not; slots past the count count not.
		if (!GetBoolParameter(material, COMPOSITE_ENABLE + i, true))
			continue;
		const maxon::String slot = FormatString("its slot @", i + 1);
		const NodeOutput part = PartShader(shaders, GetShaderParameter(material, COMPOSITE_SLOT + i, doc), depth, slot) iferr_return;
		if (!part.IsValid())
			continue;
		if (!result.IsValid())
		{
			result = part;
			continue;
		}
		const Factor mask = ReadFactor(shaders, material, COMPOSITE_MASK + 2 * i, COMPOSITE_MASK_LINK + 2 * i, 1.0, "Mask") iferr_return;
		result = Over(shaders.GetGraph(), result, part, mask) iferr_return;
	}
	OctaneDisplacementOf(shaders, material, GetShaderParameter(material, COMPOSITE_DISPLACEMENT, doc)) iferr_return;
	if (!result.IsValid())
		return OctaneDefaultSurface(shaders);
	return result;
}

static maxon::Result<NodeOutput> BuildLayered(OctaneShaders& shaders, cinema::BaseMaterial* material, maxon::Int depth)
{
	iferr_scope;
	cinema::BaseDocument* const doc = shaders.GetExporter().GetDocument();
	const maxon::Int32 count = maxon::ClampValue(GetIntParameter(material, LAYERED_COUNT, 2), maxon::Int32(1), LAYERED_SLOTS);
	// The base with its own Material Layer (BuildOctaneChannels); empty, Octane's default grey (measured).
	NodeOutput result = PartShader(shaders, GetShaderParameter(material, LAYERED_BASE, doc), depth, "its base"_s) iferr_return;
	if (!result.IsValid())
	{
		result = OctaneDefaultSurface(shaders) iferr_return;
	}
	// The layers from the first slot to the last, each over what is below (measured: the second slot's layer covers the first's). Only
	// Material Layers count: Octane ignored a Sub Material and a RefShader there (measured). The slots' own switches and amounts
	// changed nothing measured.
	for (maxon::Int32 i = 1; i < count; ++i)
	{
		cinema::BaseShader* const layer = GetShaderParameter(material, LAYERED_BASE + i, doc);
		if (!layer)
			continue;
		if (layer->GetType() != OCTANE_MATERIAL_LAYER)
		{
			shaders.NotTranslated(FormatString("its layer @ holds a \"@\", which Octane ignores there (it takes Material Layers); it is left out.", i,
				layer->GetTypeName()));
			continue;
		}
		result = ApplyOctaneMaterialLayer(shaders, layer, result) iferr_return;
	}
	OctaneDisplacementOf(shaders, material, GetShaderParameter(material, LAYERED_DISPLACEMENT, doc)) iferr_return;
	return result;
}

//----------------------------------------------------------------------------------------
// The small types
//----------------------------------------------------------------------------------------

static maxon::Result<NodeOutput> BuildNull(OctaneShaders& shaders, cinema::BaseMaterial* material)
{
	iferr_scope;
	cinema::BaseDocument* const doc = shaders.GetExporter().GetDocument();
	// Measured: a Null material shows what lies behind it whatever its opacity (0, 0.5, 1) and its "Enabled". Its medium fills it
	// (measured: an Absorption medium of 0.5 per metre leaves exp(-0.5) = 0.6065 of the white behind a cube of 1 m, with no surface of
	// its own): the volume inside the transparent surface (0.4.0).
	const OctaneSurfaceMedium medium = OctaneMediumOf(shaders, material, GetShaderParameter(material, NULLMAT_MEDIUM, doc), true, false, false) iferr_return;
	if (medium.subsurface)
		shaders.NotTranslated("a Random Walk in a Null material is not translated (Blender's subsurface belongs to a surface); the object renders as nothing."_s);
	if (GetShaderParameter(material, NULLMAT_EMISSION, doc))
		shaders.NotTranslated("the emission of a Null material is not translated."_s);
	OctaneDisplacementOf(shaders, material, GetShaderParameter(material, NULLMAT_DISPLACEMENT, doc)) iferr_return;
	if (GetBoolParameter(material, NULLMAT_AFFECT_ALPHA, false))
		shaders.NotTranslated("\"Affect alpha\" is not translated."_s);
	return Transparent(shaders.GetGraph());
}

static maxon::Result<NodeOutput> BuildShadowCatcher(OctaneShaders& shaders, cinema::BaseMaterial* material, maxon::Int depth)
{
	iferr_scope;
	if (depth > 0)
	{
		// The object setting can only follow the material an object wears.
		shaders.NotTranslated("a Shadow Catcher material inside another material is not translated; it renders transparent."_s);
		return Transparent(shaders.GetGraph());
	}
	// Blender's shadow catcher is an object setting: asked for here, made on every object wearing the material (scene_exporter.cpp).
	shaders.GetExporter().UseAttribute(maxon::String(OBJECT_SHADOW_CATCHER));
	if (!GetBoolParameter(material, SHADOWCATCHER_ENABLED, true))
		shaders.NotTranslated("a Shadow Catcher material switched off is not translated; it catches shadows still."_s);
	// The catcher's own surface, from which Blender computes the shadows it shows: white diffuse (measured: a transparent one made the
	// whole picture wrong, 3.0 for a sky of 1, once a light was in the scene). What it bounces onto other objects is a known fault:
	// Octane's catcher bounces less.
	const maxon::Int diffuse = shaders.GetGraph().Add("ShaderNodeBsdfDiffuse") iferr_return;
	shaders.GetGraph().SetInput(diffuse, "Color", cinema::Vector(1.0));
	return NodeOutput { diffuse, "BSDF"_s };
}

//----------------------------------------------------------------------------------------
// The dispatch
//----------------------------------------------------------------------------------------

maxon::Result<NodeOutput> BuildOctaneMaterialSurface(OctaneShaders& shaders, cinema::BaseMaterial* material, maxon::Int depth)
{
	iferr_scope;
	if (!material)
		return OctaneDefaultSurface(shaders);
	NodeGraph& graph = shaders.GetGraph();
	switch (material->GetType())
	{
		case OCTANE_MATERIAL:
		case OCTANE_STANDARD_SURFACE:
		{
			const NodeOutput surface = BuildOctaneChannels(shaders, material) iferr_return;
			if (surface.IsValid())
				return surface;
			return OctaneDefaultSurface(shaders);
		}
		case OCTANE_MIX_MATERIAL: return BuildMix(shaders, material, depth);
		case OCTANE_COMPOSITE_MATERIAL: return BuildComposite(shaders, material, depth);
		case OCTANE_LAYERED_MATERIAL: return BuildLayered(shaders, material, depth);
		case OCTANE_NULL_MATERIAL: return BuildNull(shaders, material);
		case OCTANE_SHADOW_CATCHER: return BuildShadowCatcher(shaders, material, depth);
		case OCTANE_PORTAL_MATERIAL:
			// Blender's portal is an area light set to "Portal" at the window, not a material: the object would have to become one.
			shaders.NotTranslated("a Portal material is not translated (Blender's portals are area lights set to \"Portal\"); the object renders as nothing."_s);
			return Transparent(graph);
		case OCTANE_OPENPBR_MATERIAL: return BuildOctaneOpenPbr(shaders, material);
		case OCTANE_PHYSICAL_OPTICS: return BuildOctanePhysicalOptics(shaders, material);
		case OCTANE_HAIR_MATERIAL: return BuildOctaneHair(shaders, material);
		case OCTANE_MATERIALX_SURFACE: return BuildOctaneMaterialX(shaders, material);
		case OCTANE_CLIPPING_MATERIAL:
			// A cut through other objects at render time, which Blender has no material for (a boolean of the meshes would be needed).
			shaders.NotTranslated("a Clipping material is not translated (Blender would need a boolean of the meshes it cuts); it renders in a plain grey."_s);
			break;
		default:
			// Any type Octane adds later. (Their average colour, the fallback before, is white for every Octane material.)
			shaders.NotTranslated(FormatString("the Octane material type \"@\" is not translated yet; it renders in a plain grey.", material->GetTypeName()));
			break;
	}
	const maxon::Int bsdf = graph.Add("ShaderNodeBsdfPrincipled") iferr_return;
	graph.SetInput(bsdf, "Base Color", cinema::Vector(0.5));
	graph.SetInput(bsdf, "Roughness", 0.5);
	return NodeOutput { bsdf, "BSDF"_s };
}

} // namespace cyclesrender
