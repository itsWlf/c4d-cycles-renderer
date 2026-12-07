// SPDX-License-Identifier: Apache-2.0
// Octane's newer material types (octane_surfaces.h). Reading order: the pin reader of Octane's dynamic nodes and small helpers,
// OpenPBR, Physical Optics, the Hair material. The measurements behind each rule are in docs/reference/c4d-sdk.md, "Octane"
// (probes internal/o8/probe_read.py, probe_faceon.py, probe_more.py, probe_emission.py, probe_hair.py).

#include "c4d.h"

#include "../scene/octane_ids.h"
#include "../scene/parameters.h"
#include "material_export.h"
#include "octane_layers.h"
#include "octane_material.h"
#include "octane_nodes.h"
#include "octane_surfaces.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
// The pin reader
//----------------------------------------------------------------------------------------

// What an input gives: a constant (a colour in the render space, or numbers; a number is its grey), or a texture's output, with the
// constant beside it as Blender's fallback.
struct PinInput
{
	cinema::Vector value;
	NodeOutput texture;

	maxon::Bool IsTextured() const { return texture.IsValid(); }
	maxon::Float64 Mean() const { return (value.x + value.y + value.z) / 3.0; }
	maxon::Float64 Largest() const { return maxon::Max(value.x, maxon::Max(value.y, value.z)); }
};

// The inputs of a dynamic node: values in OCTANE_NODE_PIN_VALUES, links in OCTANE_NODE_PIN_LINKS, both by pin id (measured in
// c4dpy: a value set through the DescID (1001, pin) is the container's entry; a shader linked through (1002, pin) a BaseLink there,
// and Octane renders the shader in place of the value).
class Pins
{
public:
	Pins(OctaneShaders& shaders, const cinema::BaseList2D* node) : _shaders(shaders), _doc(shaders.GetExporter().GetDocument())
	{
		const cinema::BaseContainer& data = node->GetDataInstanceRef();
		_values = data.GetContainerInstance(OCTANE_NODE_PIN_VALUES);
		_links = data.GetContainerInstance(OCTANE_NODE_PIN_LINKS);
	}

	// A number (a colour's mean; a switch's 0 or 1), or @p fallback where the pin holds none.
	maxon::Float64 Number(maxon::Int32 pin, maxon::Float64 fallback) const
	{
		const cinema::GeData* const data = _values ? _values->GetDataPointer(pin) : nullptr;
		if (!data)
			return fallback;
		switch (data->GetType())
		{
			case cinema::DA_REAL: return data->GetFloat();
			case cinema::DA_LONG: return maxon::Float64(data->GetInt32());
			case cinema::DA_VECTOR: { const cinema::Vector v = data->GetVector(); return (v.x + v.y + v.z) / 3.0; }
			default: return fallback;
		}
	}

	maxon::Int32 Integer(maxon::Int32 pin, maxon::Int32 fallback) const { return maxon::Int32(Number(pin, maxon::Float64(fallback))); }
	maxon::Bool Switch(maxon::Int32 pin, maxon::Bool fallback) const { return Number(pin, fallback ? 1.0 : 0.0) != 0.0; }

	// A colour, or a number as its grey.
	cinema::Vector VectorValue(maxon::Int32 pin, const cinema::Vector& fallback) const
	{
		const cinema::GeData* const data = _values ? _values->GetDataPointer(pin) : nullptr;
		if (data && data->GetType() == cinema::DA_VECTOR)
			return data->GetVector();
		return cinema::Vector(Number(pin, (fallback.x + fallback.y + fallback.z) / 3.0));
	}

	// The shader linked into @p pin, or nullptr.
	cinema::BaseShader* Link(maxon::Int32 pin) const
	{
		if (!_links)
			return nullptr;
		cinema::BaseList2D* const link = const_cast<cinema::BaseList2D*>(_links->GetLink(pin, _doc));
		return link && link->IsInstanceOf(Xbase) ? static_cast<cinema::BaseShader*>(link) : nullptr;
	}

	// The pin's value, replaced by what is linked into it (measured: an RGB Spectrum in the base colour replaces the colour).
	// @p colorData: a colour, brought into the render space (Octane's are linear Rec.709); else numbers.
	maxon::Result<PinInput> Input(maxon::Int32 pin, maxon::Bool colorData, const maxon::Char* name, const cinema::Vector& fallback)
	{
		iferr_scope;
		PinInput input;
		const cinema::Vector plain = VectorValue(pin, fallback);
		input.value = colorData ? _shaders.Color(plain) : plain;
		if (cinema::BaseShader* const shader = Link(pin))
		{
			input.texture = _shaders.Translate(shader, colorData, name) iferr_return;
		}
		return input;
	}

	// Names @p text when something is linked into @p pin.
	void NameLink(maxon::Int32 pin, const maxon::String& text) const
	{
		if (Link(pin))
			_shaders.NotTranslated(text);
	}

private:
	OctaneShaders& _shaders;
	const cinema::BaseDocument* _doc;
	const cinema::BaseContainer* _values = nullptr;
	const cinema::BaseContainer* _links = nullptr;
};

//----------------------------------------------------------------------------------------
// Small helpers
//----------------------------------------------------------------------------------------

static maxon::Result<void> SetColor(NodeGraph& graph, maxon::Int node, const maxon::Char* socket, const PinInput& input)
{
	iferr_scope;
	graph.SetInput(node, socket, input.value);
	if (input.IsTextured())
	{
		graph.Link(input.texture, node, socket) iferr_return;
	}
	return maxon::OK;
}

// A number socket: the constant's mean, or the texture (Blender takes a colour's luminance), times @p factor.
static maxon::Result<void> SetNumber(OctaneShaders& shaders, maxon::Int node, const maxon::Char* socket, const PinInput& input, maxon::Float64 factor = 1.0)
{
	iferr_scope;
	shaders.GetGraph().SetInput(node, socket, input.Mean() * factor);
	if (!input.IsTextured())
		return maxon::OK;
	NodeOutput value = input.texture;
	if (factor != 1.0)
	{
		value = shaders.Math("MULTIPLY", value, factor) iferr_return;
	}
	shaders.GetGraph().Link(value, node, socket) iferr_return;
	return maxon::OK;
}

// A colour times a constant colour (component by component).
static maxon::Result<PinInput> Tinted(OctaneShaders& shaders, const PinInput& color, const cinema::Vector& factor)
{
	iferr_scope;
	if (factor == cinema::Vector(1.0))
		return color;
	PinInput result;
	result.value = cinema::Vector(color.value.x * factor.x, color.value.y * factor.y, color.value.z * factor.z);
	if (color.IsTextured())
	{
		NodeGraph& graph = shaders.GetGraph();
		const maxon::Int multiply = graph.Add("ShaderNodeVectorMath") iferr_return;
		graph.SetProperty(multiply, "operation", "MULTIPLY"_s);
		graph.Link(color.texture, multiply, "Vector") iferr_return;
		graph.SetInput(multiply, "Vector_001", factor);
		result.texture = NodeOutput { multiply, "Vector"_s };
	}
	return result;
}

// A colour times a number input (a constant or a texture's grey).
static maxon::Result<PinInput> Weighted(OctaneShaders& shaders, const PinInput& color, const PinInput& weight)
{
	iferr_scope;
	if (!weight.IsTextured())
		return Tinted(shaders, color, cinema::Vector(weight.Mean()));
	NodeGraph& graph = shaders.GetGraph();
	const maxon::Int multiply = graph.Add("ShaderNodeMix") iferr_return;
	graph.SetProperty(multiply, "data_type", "RGBA"_s);
	graph.SetProperty(multiply, "blend_type", "MULTIPLY"_s);
	graph.SetInput(multiply, "Factor_Float", 1.0);
	SetColor(graph, multiply, "A_Color", color) iferr_return;
	graph.Link(weight.texture, multiply, "B_Color") iferr_return;
	PinInput result;
	result.value = color.value * weight.Mean();
	result.texture = NodeOutput { multiply, "Result_Color"_s };
	return result;
}

// The bump (a height texture, its height in metres as the Octane Material's: measured there) and the normal map of a dynamic node, as
// Blender's Bump and Normal Map nodes; invalid when neither is linked.
static maxon::Result<NodeOutput> PinBumpAndNormal(OctaneShaders& shaders, const Pins& pins, maxon::Int32 bumpPin, maxon::Int32 heightPin, maxon::Int32 normalPin)
{
	iferr_scope;
	NodeGraph& graph = shaders.GetGraph();
	NodeOutput normal;
	if (cinema::BaseShader* const shader = pins.Link(normalPin))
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
	if (cinema::BaseShader* const shader = pins.Link(bumpPin))
	{
		const NodeOutput texture = shaders.Translate(shader, false, "Bump") iferr_return;
		if (texture.IsValid())
		{
			const maxon::Int node = graph.Add("ShaderNodeBump") iferr_return;
			graph.SetInput(node, "Strength", 1.0);
			graph.SetInput(node, "Distance", heightPin != NOTOK ? pins.Number(heightPin, 0.001) : 0.001);
			graph.Link(texture, node, "Height") iferr_return;
			if (normal.IsValid())
			{
				graph.Link(normal, node, "Normal") iferr_return;
			}
			normal = NodeOutput { node, "Normal"_s };
		}
	}
	return normal;
}

// @p normal with the Round Edges shader linked into @p pin on top (a Bevel node, Cycles only).
static maxon::Result<NodeOutput> PinRoundEdges(OctaneShaders& shaders, const Pins& pins, maxon::Int32 pin, const NodeOutput& normal)
{
	iferr_scope;
	cinema::BaseShader* const shader = pins.Link(pin);
	if (!shader)
		return normal;
	const NodeOutput rounded = shaders.RoundEdges(shader, normal) iferr_return;
	return rounded.IsValid() ? rounded : normal;
}

// @p surface with the Material Layer linked into @p pin laid over it (ApplyOctaneMaterialLayer).
static maxon::Result<NodeOutput> WithMaterialLayer(OctaneShaders& shaders, cinema::BaseShader* layer, const NodeOutput& surface)
{
	if (!layer)
		return surface;
	return ApplyOctaneMaterialLayer(shaders, layer, surface);
}

// (1 - f) @p a + f @p b, Blender's Mix Shader; f a constant or a texture's grey.
static maxon::Result<NodeOutput> MixShaders(OctaneShaders& shaders, const NodeOutput& a, const NodeOutput& b, const PinInput& factor)
{
	iferr_scope;
	if (!factor.IsTextured() && factor.Largest() <= 0.0)
		return a;
	if (!factor.IsTextured() && factor.Mean() >= 1.0)
		return b;
	NodeGraph& graph = shaders.GetGraph();
	const maxon::Int mix = graph.Add("ShaderNodeMixShader") iferr_return;
	graph.SetInput(mix, "Fac", maxon::Clamp01(factor.Mean()));
	if (factor.IsTextured())
	{
		const NodeOutput gray = shaders.Gray(factor.texture) iferr_return;
		graph.Link(gray, mix, "Fac") iferr_return;
	}
	graph.Link(a, mix, 1) iferr_return;
	graph.Link(b, mix, 2) iferr_return;
	return NodeOutput { mix, "Shader"_s };
}

// 1 on an object's front, 0 on its back (Octane's emission of these materials is one-sided: measured, a plane seen from behind
// renders no emission).
static maxon::Result<NodeOutput> FrontOnly(NodeGraph& graph)
{
	iferr_scope;
	const maxon::Int geometry = graph.Add("ShaderNodeNewGeometry") iferr_return;
	const maxon::Int front = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(front, "operation", "SUBTRACT"_s);
	graph.SetInput(front, "Value", 1.0);
	graph.Link(NodeOutput { geometry, "Backfacing"_s }, front, "Value_001") iferr_return;
	return NodeOutput { front, "Value"_s };
}

//----------------------------------------------------------------------------------------
// OpenPBR
//----------------------------------------------------------------------------------------

// OpenPBR's diffuse models, measured face on under a uniform white on a base without specular, from the front (Octane renders a
// plane's back otherwise: "Oren-Nayar (energy preserving)" 0.514 at roughness 1 from behind, 0.997 from the front):
// - "Oren-Nayar (energy preserving)" (3, the default) is OpenPBR's EON, which Blender's Principled BSDF implements as its Diffuse
//   Roughness: taken 1:1 (Octane keeps a white base at 1 (0.997) and a grey of 0.5 at 0.878 of it, 0.439);
// - "Oren-Nayar" (2) darkens a white base to 0.635 at 1: Oren-Nayar's A = 1 - 0.5 s / (s + 0.33) with s = 0.892 r^2 fitted there,
//   a darkening of the base colour (a look-alike, as the Octane Material's: OctaneOrenNayarDarkening);
// - "Octane" (0), "Lambertian" (1) and "Burley" (4) keep it all (1.0 at 1): no roughness.
static maxon::Float64 OpenPbrOrenNayarDarkening(maxon::Float64 r)
{
	const maxon::Float64 s = 0.892 * r * r;
	return 1.0 - 0.5 * s / (s + 0.33);
}

// Names what of OpenPBR is not translated.
static void NameOpenPbr(OctaneShaders& shaders, const Pins& pins)
{
	if (pins.Number(PBR_SPECULAR_HAZE, 0.0) > 0.0)
		shaders.NotTranslated("its specular haze is not translated."_s);
	if (pins.Number(PBR_RETRO_REFLECTIVITY, 0.0) > 0.0)
		shaders.NotTranslated("its specular retro-reflectivity is not translated."_s);
	if (pins.Number(PBR_TRANSMISSION_DEPTH, 0.0) > 0.0)
		shaders.NotTranslated("the transmission depth is not translated; the transmission colour tints the surface, whatever the thickness."_s);
	if (pins.VectorValue(PBR_SCATTER, cinema::Vector(0.0)) != cinema::Vector(0.0))
		shaders.NotTranslated("the transmission's scatter is not translated."_s);
	if (pins.Number(PBR_DISPERSION_SCALE, 0.0) > 0.0)
		shaders.NotTranslated("dispersion is not translated."_s);
	if (pins.Integer(PBR_PRIORITY, 0) != 0)
		shaders.NotTranslated("its dielectric priority is not translated."_s);
	if (pins.Switch(PBR_THIN_WALL, false))
		shaders.NotTranslated("\"Thin wall\" is not translated; it refracts as a solid."_s);
	if (!pins.Switch(PBR_SMOOTH, true))
		shaders.NotTranslated("\"Smooth\" off (flat shading) is not translated; the mesh's own shading is used."_s);
	if (pins.Switch(PBR_FAKE_SHADOWS, false))
		shaders.NotTranslated("\"Fake shadows\" is not translated."_s);
	if (pins.Switch(PBR_AFFECT_ALPHA, false))
		shaders.NotTranslated("\"Affect alpha\" is not translated."_s);
	if (pins.Number(PBR_COAT_WEIGHT, 0.0) > 0.0 && pins.Number(PBR_COAT_ANISOTROPY, 0.0) != 0.0)
		shaders.NotTranslated("the coat's anisotropy is not translated."_s);
	if ((pins.Number(PBR_COAT_WEIGHT, 0.0) > 0.0 || pins.Link(PBR_COAT_WEIGHT)) && pins.Number(PBR_COAT_DARKENING, 1.0) > 0.0)
		shaders.NotTranslated("the coat's darkening of the base is not translated; the base under the coat may render brighter than in Octane."_s);
	pins.NameLink(PBR_EMISSION, "an emission shader in its \"Emission\" pin is not translated (Octane renders none from it either); its emission luminance and colour are."_s);
	pins.NameLink(PBR_TANGENT, "its tangent is not translated."_s);
	pins.NameLink(PBR_COAT_TANGENT, "the coat's tangent is not translated."_s);
	pins.NameLink(PBR_COAT_BUMP, "the coat's own bump is not translated."_s);
	pins.NameLink(PBR_SPECULAR_IOR, "a texture in the specular IOR is not translated; its value is used."_s);
	pins.NameLink(PBR_SPECULAR_ANISOTROPY, "a texture in the specular anisotropy is not translated; its value is used."_s);
}

maxon::Result<NodeOutput> BuildOctaneOpenPbr(OctaneShaders& shaders, cinema::BaseMaterial* material)
{
	iferr_scope;
	NodeGraph& graph = shaders.GetGraph();
	Pins pins(shaders, material);

	// --- read (defaults as the container of a new material holds them: probe_read.py)
	PinInput base = pins.Input(PBR_BASE_COLOR, true, "Base color", cinema::Vector(0.8)) iferr_return;
	const PinInput weight = pins.Input(PBR_BASE_WEIGHT, false, "Base weight", cinema::Vector(1.0)) iferr_return;
	const PinInput metalness = pins.Input(PBR_METALNESS, false, "Metalness", cinema::Vector(0.0)) iferr_return;
	const PinInput specularWeight = pins.Input(PBR_SPECULAR_WEIGHT, false, "Specular weight", cinema::Vector(1.0)) iferr_return;
	const PinInput specularColor = pins.Input(PBR_SPECULAR_COLOR, true, "Specular color", cinema::Vector(1.0)) iferr_return;
	const PinInput roughness = pins.Input(PBR_SPECULAR_ROUGHNESS, false, "Specular roughness", cinema::Vector(0.3)) iferr_return;
	const PinInput transmission = pins.Input(PBR_TRANSMISSION_WEIGHT, false, "Transmission weight", cinema::Vector(0.0)) iferr_return;
	const PinInput transmissionColor = pins.Input(PBR_TRANSMISSION_COLOR, true, "Transmission color", cinema::Vector(1.0)) iferr_return;
	// Its medium and displacement as the Octane Material's (0.4.0 O2 step 4): a medium only where it transmits.
	const OctaneSurfaceMedium medium = OctaneMediumOf(shaders, material, pins.Link(PBR_MEDIUM), transmission.IsTextured() || transmission.Largest() > 0.0,
		false, false) iferr_return;
	if (medium.subsurface)
		shaders.NotTranslated("a Random Walk in its medium is not translated; its own subsurface is."_s);
	OctaneDisplacementOf(shaders, material, pins.Link(PBR_DISPLACEMENT)) iferr_return;
	const PinInput subsurface = pins.Input(PBR_SUBSURFACE_WEIGHT, false, "Subsurface weight", cinema::Vector(0.0)) iferr_return;
	const PinInput subsurfaceColor = pins.Input(PBR_SUBSURFACE_COLOR, true, "Subsurface color", cinema::Vector(0.8)) iferr_return;
	const PinInput coat = pins.Input(PBR_COAT_WEIGHT, false, "Coat weight", cinema::Vector(0.0)) iferr_return;
	const PinInput coatColor = pins.Input(PBR_COAT_COLOR, true, "Coat color", cinema::Vector(1.0)) iferr_return;
	const PinInput coatRoughness = pins.Input(PBR_COAT_ROUGHNESS, false, "Coat roughness", cinema::Vector(0.0)) iferr_return;
	const PinInput fuzz = pins.Input(PBR_FUZZ_WEIGHT, false, "Fuzz weight", cinema::Vector(0.0)) iferr_return;
	const PinInput fuzzColor = pins.Input(PBR_FUZZ_COLOR, true, "Fuzz color", cinema::Vector(1.0)) iferr_return;
	const PinInput fuzzRoughness = pins.Input(PBR_FUZZ_ROUGHNESS, false, "Fuzz roughness", cinema::Vector(0.5)) iferr_return;
	const PinInput luminance = pins.Input(PBR_EMISSION_LUMINANCE, false, "Emission luminance", cinema::Vector(0.0)) iferr_return;
	const PinInput emissionColor = pins.Input(PBR_EMISSION_COLOR, true, "Emission color", cinema::Vector(1.0)) iferr_return;
	const PinInput opacity = pins.Input(PBR_OPACITY, false, "Opacity", cinema::Vector(1.0)) iferr_return;
	const PinInput diffuseRoughness = pins.Input(PBR_DIFFUSE_ROUGHNESS, false, "Diffuse roughness", cinema::Vector(0.0)) iferr_return;
	NodeOutput normal = PinBumpAndNormal(shaders, pins, PBR_BUMP, PBR_BUMP_HEIGHT, PBR_NORMAL) iferr_return;
	normal = PinRoundEdges(shaders, pins, PBR_ROUND_EDGES, normal) iferr_return;
	const NodeOutput coatNormal = PinBumpAndNormal(shaders, pins, NOTOK, NOTOK, PBR_COAT_NORMAL) iferr_return;
	NameOpenPbr(shaders, pins);

	// --- the colour: base x weight, darkened by the diffuse model (the non-metal part), mixed towards the subsurface colour
	base = Weighted(shaders, base, weight) iferr_return;
	const maxon::Int32 diffuseModel = pins.Integer(PBR_DIFFUSE_MODEL, 3);
	const maxon::Float64 darkening = diffuseModel == 2 ? OpenPbrOrenNayarDarkening(maxon::Clamp01(pins.Number(PBR_DIFFUSE_ROUGHNESS, 0.0))) : 1.0;
	if (diffuseModel == 2 && diffuseRoughness.IsTextured())
		shaders.NotTranslated("a texture in the diffuse roughness of the \"Oren-Nayar\" model is not translated; its value darkens the base colour."_s);
	if (darkening < 1.0)
	{
		const maxon::Float64 kept = metalness.IsTextured() ? darkening : 1.0 - (1.0 - darkening) * (1.0 - maxon::Clamp01(metalness.Mean()));
		base = Tinted(shaders, base, cinema::Vector(kept)) iferr_return;
	}
	if (subsurface.IsTextured() || subsurface.Mean() > 0.0)
	{
		const maxon::Float64 amount = maxon::Clamp01(subsurface.Mean());
		const NodeOutput mixed = shaders.MixColor(amount, base.texture, base.value, subsurfaceColor.texture, subsurfaceColor.value) iferr_return;
		base.value = base.value + (subsurfaceColor.value - base.value) * amount;
		base.texture = (base.IsTextured() || subsurfaceColor.IsTextured()) ? mixed : NodeOutput();
	}

	// The thin film in micrometres, only with its weight (Blender's thickness is in nanometres).
	const maxon::Float64 filmWeight = pins.Number(PBR_FILM_WEIGHT, 0.0);
	const maxon::Float64 film = filmWeight > 0.0 ? maxon::Max(0.0, pins.Number(PBR_FILM_THICKNESS, 0.5)) * 1000.0 : 0.0;
	if (filmWeight > 0.0 && filmWeight < 1.0)
		shaders.NotTranslated("the thin film's weight between 0 and 1 is not translated; the film covers the whole surface."_s);

	// The emission: the luminance times the colour is the radiance seen (measured: 0.1 renders 0.1, 0.5 with a colour of (1, 0.5,
	// 0.25) that colour), whatever the weight (0, 0.5, 1 and 2 render alike); from the front only.
	const maxon::Bool emits = luminance.IsTextured() || luminance.Mean() > 0.0;
	NodeOutput front;
	if (emits)
	{
		front = FrontOnly(graph) iferr_return;
	}

	auto principled = [&](maxon::Bool glass) -> maxon::Result<maxon::Int>
	{
		iferr_scope;
		const maxon::Int bsdf = graph.Add("ShaderNodeBsdfPrincipled") iferr_return;
		if (glass)
		{
			// Octane's transmission colour tints a ball more than Blender's base colour does (measured: 0.5 lets 0.300 through a ball,
			// 0.25 0.116; Blender's base colours of 0.5^1.65 and 0.25^1.65 let 0.338 and 0.135 through): the colour to the power of 1.8
			// in Rec.709 (a fit on balls; a plane of 0.5 renders lighter in Octane, 0.598).
			PinInput tint = transmissionColor;
			const cinema::Vector stored = pins.VectorValue(PBR_TRANSMISSION_COLOR, cinema::Vector(1.0));
			tint.value = shaders.Color(cinema::Vector(maxon::Pow(maxon::Max(0.0, stored.x), 1.8), maxon::Pow(maxon::Max(0.0, stored.y), 1.8),
				maxon::Pow(maxon::Max(0.0, stored.z), 1.8)));
			if (tint.IsTextured())
			{
				const maxon::Int power = graph.Add("ShaderNodeVectorMath") iferr_return;
				graph.SetProperty(power, "operation", "POWER"_s);
				graph.Link(transmissionColor.texture, power, "Vector") iferr_return;
				graph.SetInput(power, "Vector_001", cinema::Vector(1.8));
				tint.texture = NodeOutput { power, "Vector"_s };
			}
			SetColor(graph, bsdf, "Base Color", tint) iferr_return;
			graph.SetInput(bsdf, "Transmission Weight", 1.0);
		}
		else
		{
			SetColor(graph, bsdf, "Base Color", base) iferr_return;
			SetNumber(shaders, bsdf, "Metallic", metalness) iferr_return;
			if (diffuseModel == 3)
			{
				SetNumber(shaders, bsdf, "Diffuse Roughness", diffuseRoughness) iferr_return;
			}
			SetNumber(shaders, bsdf, "Subsurface Weight", subsurface) iferr_return;
			// OpenPBR's radius (a number) times its scale (a colour): Blender's radius per channel times its scale, taken in metres
			// (measured on a ball of 84 cm: a radius of 1 lets it glow through, as it does in Octane).
			graph.SetInput(bsdf, "Subsurface Radius", pins.VectorValue(PBR_SUBSURFACE_SCALE, cinema::Vector(1.0, 0.5, 0.25)));
			graph.SetInput(bsdf, "Subsurface Scale", maxon::Max(0.0, pins.Number(PBR_SUBSURFACE_RADIUS, 1.0)));
			graph.SetInput(bsdf, "Subsurface Anisotropy", maxon::Clamp01(pins.Number(PBR_SUBSURFACE_ANISOTROPY, 0.0)));
		}
		// A specular weight of 1 is the Principled BSDF's level of 0.5 (measured: 0.5 halves the reflection, 0.0234 against 0.0494);
		// its colour tints it (measured: (1, 0.5, 0.25) over black (0.0451, 0.0226, 0.0113)).
		SetNumber(shaders, bsdf, "Specular IOR Level", specularWeight, 0.5) iferr_return;
		SetColor(graph, bsdf, "Specular Tint", specularColor) iferr_return;
		SetNumber(shaders, bsdf, "Roughness", roughness) iferr_return;
		graph.SetInput(bsdf, "IOR", maxon::Max(1.0, pins.Number(PBR_SPECULAR_IOR, 1.5)));
		graph.SetInput(bsdf, "Anisotropic", maxon::Clamp01(pins.Number(PBR_SPECULAR_ANISOTROPY, 0.0)));
		SetNumber(shaders, bsdf, "Coat Weight", coat) iferr_return;
		SetColor(graph, bsdf, "Coat Tint", coatColor) iferr_return;
		SetNumber(shaders, bsdf, "Coat Roughness", coatRoughness) iferr_return;
		graph.SetInput(bsdf, "Coat IOR", maxon::Max(1.0, pins.Number(PBR_COAT_IOR, 1.6)));
		SetNumber(shaders, bsdf, "Sheen Weight", fuzz) iferr_return;
		SetColor(graph, bsdf, "Sheen Tint", fuzzColor) iferr_return;
		SetNumber(shaders, bsdf, "Sheen Roughness", fuzzRoughness) iferr_return;
		graph.SetInput(bsdf, "Thin Film Thickness", film);
		graph.SetInput(bsdf, "Thin Film IOR", maxon::Max(1.0, pins.Number(PBR_FILM_IOR, 1.4)));
		SetNumber(shaders, bsdf, "Alpha", opacity) iferr_return;
		if (emits)
		{
			SetColor(graph, bsdf, "Emission Color", emissionColor) iferr_return;
			graph.SetInput(bsdf, "Emission Strength", luminance.Mean());
			NodeOutput strength = front;
			if (luminance.IsTextured())
			{
				const maxon::Int multiply = graph.Add("ShaderNodeMath") iferr_return;
				graph.SetProperty(multiply, "operation", "MULTIPLY"_s);
				graph.Link(luminance.texture, multiply, "Value") iferr_return;
				graph.Link(front, multiply, "Value_001") iferr_return;
				strength = NodeOutput { multiply, "Value"_s };
			}
			else
			{
				strength = shaders.Math("MULTIPLY", front, luminance.Mean()) iferr_return;
			}
			graph.Link(strength, bsdf, "Emission Strength") iferr_return;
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

	// The Principled BSDF has one colour for the diffuse and the transmission where OpenPBR has two: the part that transmits and the
	// part that does not are two BSDFs mixed by the transmission weight (measured: half a red base and half clear glass render the mean).
	const maxon::Int opaque = principled(false) iferr_return;
	NodeOutput surface { opaque, "BSDF"_s };
	if (transmission.IsTextured() || transmission.Largest() > 0.0)
	{
		const maxon::Int glass = principled(true) iferr_return;
		surface = MixShaders(shaders, surface, NodeOutput { glass, "BSDF"_s }, transmission) iferr_return;
	}
	return WithMaterialLayer(shaders, pins.Link(PBR_MATERIAL_LAYER), surface);
}

//----------------------------------------------------------------------------------------
// Physical Optics
//----------------------------------------------------------------------------------------

static void NamePhysicalOptics(OctaneShaders& shaders, const Pins& pins)
{
	shaders.NotTranslated("Physical Optics is translated as a look-alike: its albedo as a diffuse colour, its transmission as a refraction, the reflection "
		"of its IOR, metal, roughness and thin film; its optical effects are not."_s);
	if (pins.Number(PO_GRATING_WEIGHT, 1.0) > 0.0 && pins.Number(PO_GRATING_HEIGHT, 0.0) > 0.0)
		shaders.NotTranslated("its diffraction grating is not translated."_s);
	if (pins.Number(PO_BIREFRINGENCE, 0.0) != 0.0)
		shaders.NotTranslated("its birefringence (extraordinary IOR delta) is not translated."_s);
	if (pins.Number(PO_FILM_BIREFRINGENCE, 0.0) != 0.0)
		shaders.NotTranslated("the thin film's birefringence is not translated."_s);
	if (pins.Number(PO_POLARIZER, 0.0) > 0.0)
		shaders.NotTranslated("the thin film's polarizer is not translated."_s);
	if (pins.Number(PO_DISPERSION, 0.0) > 0.0)
		shaders.NotTranslated("dispersion is not translated."_s);
	if (pins.Switch(PO_RETRO_REFLECTIVE, false))
		shaders.NotTranslated("\"Retro-reflective\" is not translated."_s);
	if (pins.Number(PO_COHERENCE, 100.0) < 100.0)
		shaders.NotTranslated("its light coherence is not translated."_s);
	if (pins.Switch(PO_THIN_WALL, false))
		shaders.NotTranslated("\"Thin wall\" is not translated; it refracts as a solid."_s);
	if (pins.Integer(PO_PRIORITY, 0) != 0)
		shaders.NotTranslated("its dielectric priority is not translated."_s);
	if (!pins.Switch(PO_SMOOTH, true))
		shaders.NotTranslated("\"Smooth\" off (flat shading) is not translated; the mesh's own shading is used."_s);
	pins.NameLink(PO_IOR, "a texture in its IOR is not translated; its value is used."_s);
	pins.NameLink(PO_TRANSMISSION, "a texture in its transmission is not translated; its value is used."_s);
}

maxon::Result<NodeOutput> BuildOctanePhysicalOptics(OctaneShaders& shaders, cinema::BaseMaterial* material)
{
	iferr_scope;
	NodeGraph& graph = shaders.GetGraph();
	Pins pins(shaders, material);
	NamePhysicalOptics(shaders, pins);

	PinInput albedo = pins.Input(PO_ALBEDO, true, "Albedo", cinema::Vector(0.7)) iferr_return;
	const PinInput metallic = pins.Input(PO_METALLIC, false, "Metallic", cinema::Vector(0.0)) iferr_return;
	const PinInput edgeTint = pins.Input(PO_EDGE_TINT, true, "Metallic edge tint", cinema::Vector(1.0)) iferr_return;
	const PinInput roughness = pins.Input(PO_ROUGHNESS, false, "Roughness", cinema::Vector(0.1)) iferr_return;
	const PinInput opacity = pins.Input(PO_OPACITY, false, "Opacity", cinema::Vector(1.0)) iferr_return;
	const cinema::Vector transmission = pins.VectorValue(PO_TRANSMISSION, cinema::Vector(0.0));
	const maxon::Float64 ior = maxon::Max(1.0, pins.Number(PO_IOR, 1.5));
	// Its medium and displacement as the Octane Material's (0.4.0 O2 step 4, untested against Octane): a medium only where it transmits.
	const OctaneSurfaceMedium medium = OctaneMediumOf(shaders, material, pins.Link(PO_MEDIUM), transmission != cinema::Vector(0.0), false, false) iferr_return;
	if (medium.subsurface)
		shaders.NotTranslated("a Random Walk in its medium is not translated."_s);
	OctaneDisplacementOf(shaders, material, pins.Link(PO_DISPLACEMENT)) iferr_return;
	NodeOutput normal = PinBumpAndNormal(shaders, pins, PO_BUMP, PO_BUMP_HEIGHT, PO_NORMAL) iferr_return;
	normal = PinRoundEdges(shaders, pins, PO_ROUND_EDGES, normal) iferr_return;

	// The transmission t a colour per crossing (a look-alike: measured on balls of albedo 0.7, t = 0.25, 0.5 and 1 render 0.727, 0.781
	// and 0.986 face on, about 0.04 + 0.96 x 0.7 (1 - t^2) + t^2): Blender's Refraction BSDF of colour t (t^2 through two crossings) is
	// added, the albedo darkened by 1 - t^2. The metal's part transmits nothing.
	const cinema::Vector passing(transmission.x * transmission.x, transmission.y * transmission.y, transmission.z * transmission.z);
	const maxon::Bool transmits = passing != cinema::Vector(0.0);
	if (transmits)
	{
		albedo = Tinted(shaders, albedo, cinema::Vector(1.0) - cinema::Vector(maxon::Clamp01(passing.x), maxon::Clamp01(passing.y), maxon::Clamp01(passing.z))) iferr_return;
	}

	const maxon::Int bsdf = graph.Add("ShaderNodeBsdfPrincipled") iferr_return;
	SetColor(graph, bsdf, "Base Color", albedo) iferr_return;
	SetNumber(shaders, bsdf, "Metallic", metallic) iferr_return;
	// Where it transmits, the reflection is left to the refraction's side as Octane's glass shows it (a ball of white transmission renders
	// 0.99 at its middle, not 1.04).
	graph.SetInput(bsdf, "Specular IOR Level", 0.5 * (1.0 - maxon::Clamp01(maxon::Max(passing.x, maxon::Max(passing.y, passing.z)))));
	// The edge tint as the metal's F82 tint (Blender's Specular Tint on a metal); white leaves a dielectric's reflection as it is.
	SetColor(graph, bsdf, "Specular Tint", edgeTint) iferr_return;
	SetNumber(shaders, bsdf, "Roughness", roughness) iferr_return;
	graph.SetInput(bsdf, "IOR", ior);
	// Film thickness in micrometres (its label), Blender's in nanometres.
	graph.SetInput(bsdf, "Thin Film Thickness", maxon::Max(0.0, pins.Number(PO_FILM_THICKNESS, 0.0)) * 1000.0);
	graph.SetInput(bsdf, "Thin Film IOR", maxon::Max(1.0, pins.Number(PO_FILM_IOR, 1.45)));
	if (normal.IsValid())
	{
		graph.Link(normal, bsdf, "Normal") iferr_return;
	}
	NodeOutput surface { bsdf, "BSDF"_s };
	if (transmits)
	{
		const maxon::Int refraction = graph.Add("ShaderNodeBsdfRefraction") iferr_return;
		graph.SetProperty(refraction, "distribution", "GGX"_s);
		const maxon::Float64 notMetal = metallic.IsTextured() ? 1.0 : 1.0 - maxon::Clamp01(metallic.Mean());
		graph.SetInput(refraction, "Color", shaders.Color(transmission) * notMetal);
		SetNumber(shaders, refraction, "Roughness", roughness) iferr_return;
		graph.SetInput(refraction, "IOR", ior);
		if (normal.IsValid())
		{
			graph.Link(normal, refraction, "Normal") iferr_return;
		}
		const maxon::Int add = graph.Add("ShaderNodeAddShader") iferr_return;
		graph.Link(surface, add, maxon::Int(0)) iferr_return;
		graph.Link(NodeOutput { refraction, "BSDF"_s }, add, 1) iferr_return;
		surface = NodeOutput { add, "Shader"_s };
	}
	// Opacity: what is not opaque is transparent (measured: 0.5 lets half the white behind through).
	if (opacity.IsTextured() || opacity.Mean() < 1.0)
	{
		const maxon::Int transparent = graph.Add("ShaderNodeBsdfTransparent") iferr_return;
		graph.SetInput(transparent, "Color", cinema::Vector(1.0));
		surface = MixShaders(shaders, NodeOutput { transparent, "BSDF"_s }, surface, opacity) iferr_return;
	}
	return WithMaterialLayer(shaders, pins.Link(PO_MATERIAL_LAYER), surface);
}

//----------------------------------------------------------------------------------------
// Hair
//----------------------------------------------------------------------------------------

// A value of the Hair material with the texture beside it (its link replaces it, as Octane's links do elsewhere; untested here).
static maxon::Result<PinInput> HairInput(OctaneShaders& shaders, cinema::BaseMaterial* material, maxon::Int32 valueId, maxon::Int32 linkId,
	maxon::Bool colorData, const maxon::Char* name, const cinema::Vector& fallback)
{
	iferr_scope;
	PinInput input;
	const cinema::GeData data = GetParameterData(material, valueId);
	cinema::Vector plain = fallback;
	if (data.GetType() == cinema::DA_VECTOR)
		plain = data.GetVector();
	else if (data.GetType() == cinema::DA_REAL)
		plain = cinema::Vector(data.GetFloat());
	input.value = colorData ? shaders.Color(plain) : plain;
	if (cinema::BaseShader* const shader = GetShaderParameter(material, linkId, shaders.GetExporter().GetDocument()))
	{
		input.texture = shaders.Translate(shader, colorData, name) iferr_return;
	}
	return input;
}

// Octane's offset (0..1) as Blender's (radians), a look-alike: on a mesh ball of albedo 0.1 Octane's 0.25, 0.5 and 1 darken it as
// Blender's 0.28, 0.32 and 0.34 rad do (measured: 0.548, 0.525, 0.518 against 0.557 at 0; Blender's 0.25 and 0.5 rad 0.551 and
// 0.463); interpolated linearly between.
static maxon::Float64 OctaneHairOffset(maxon::Float64 offset)
{
	static const maxon::Float64 at[4] = { 0.0, 0.25, 0.5, 1.0 }, radians[4] = { 0.0, 0.28, 0.32, 0.34 };
	const maxon::Float64 o = maxon::Clamp01(offset);
	for (maxon::Int i = 1; i < 4; ++i)
	{
		if (o <= at[i])
			return radians[i - 1] + (radians[i] - radians[i - 1]) * (o - at[i - 1]) / (at[i] - at[i - 1]);
	}
	return radians[3];
}

static void NameHair(OctaneShaders& shaders, cinema::BaseMaterial* material)
{
	cinema::BaseDocument* const doc = shaders.GetExporter().GetDocument();
	if (GetVectorParameter(material, HAIRMAT_SPECULAR, cinema::Vector(1.0)) != cinema::Vector(1.0) || GetShaderParameter(material, HAIRMAT_SPECULAR_LINK, doc))
		shaders.NotTranslated("the hair's specular colour is not translated (Blender's Principled Hair BSDF has none); it reflects white."_s);
	if (GetBoolParameter(material, HAIRMAT_USE_RANDOMNESS, true) && GetFloatParameter(material, HAIRMAT_RANDOM_INTENSITY, 0.0) > 0.0)
		shaders.NotTranslated("the hair's randomness is not translated; every strand has the same colour."_s);
	if (GetShaderParameter(material, HAIRMAT_IOR_LINK, doc))
		shaders.NotTranslated("a texture in the hair's IOR is not translated; its value is used."_s);
	if (GetShaderParameter(material, HAIRMAT_OFFSET_LINK, doc))
		shaders.NotTranslated("a texture in the hair's offset is not translated; its value is used."_s);
}

maxon::Result<NodeOutput> BuildOctaneHair(OctaneShaders& shaders, cinema::BaseMaterial* material)
{
	iferr_scope;
	NodeGraph& graph = shaders.GetGraph();
	cinema::BaseDocument* const doc = shaders.GetExporter().GetDocument();
	NameHair(shaders, material);

	const maxon::Int hair = graph.Add("ShaderNodeBsdfHairPrincipled") iferr_return;
	graph.SetProperty(hair, "model", "CHIANG"_s);
	// The colour as Blender's direct colouring, which Eevee shades too (as a diffuse of that colour, measured; it ignores Blender's
	// melanin parametrization and renders a brown default). Octane's albedo is Blender's colour (measured on a mesh ball: albedo 0.1
	// renders 0.557 in both, (0.2, 0.4, 0.6) (0.782, 0.907, 0.973) and (0.784, 0.907, 0.970)).
	graph.SetProperty(hair, "parametrization", "COLOR"_s);
	if (GetIntParameter(material, HAIRMAT_MODE, HAIRMAT_MODE_ALBEDO) == HAIRMAT_MODE_MELANIN)
	{
		// Melanin and pheomelanin, a look-alike: each a quantity -ln(1 - x) of its pigment (Blender's scale), times an absorption per
		// unit fitted to Octane's balls (melanin 0.2 and pheomelanin 0.5 on a mesh ball, each turned into the albedo that renders alike:
		// eumelanin (0.466, 0.695, 1.41), pheomelanin (0.16, 0.275, 0.75); Blender's own are (0.506, 0.841, 1.653) and (0.343, 0.733,
		// 1.924)), the absorption turned into the colour Blender's direct colouring maps back to it (Chiang's formula at the azimuthal
		// roughness). Octane renders both together lighter than either alone, which no sum of absorptions does.
		shaders.NotTranslated("the hair's melanin and pheomelanin are a look-alike (fitted on each alone; Octane renders the two together otherwise)."_s);
		const maxon::Float64 e = -maxon::Ln(1.0 - maxon::ClampValue(GetFloatParameter(material, HAIRMAT_MELANIN, 0.0), 0.0, 0.9999));
		const maxon::Float64 p = -maxon::Ln(1.0 - maxon::ClampValue(GetFloatParameter(material, HAIRMAT_PHEOMELANIN, 0.0), 0.0, 0.9999));
		const cinema::Vector absorption = cinema::Vector(0.466, 0.695, 1.41) * e + cinema::Vector(0.16, 0.275, 0.75) * p;
		const maxon::Float64 b = maxon::Clamp01(GetFloatParameter(material, HAIRMAT_AZIM_ROUGHNESS, 0.2));
		const maxon::Float64 d = 5.969 - 0.215 * b + 2.532 * b * b - 10.73 * b * b * b + 5.574 * b * b * b * b + 0.245 * b * b * b * b * b;
		const cinema::Vector color(maxon::Exp(-d * maxon::Sqrt(absorption.x)), maxon::Exp(-d * maxon::Sqrt(absorption.y)), maxon::Exp(-d * maxon::Sqrt(absorption.z)));
		graph.SetInput(hair, "Color", shaders.Color(color));
		if (GetShaderParameter(material, HAIRMAT_MELANIN_LINK, doc) || GetShaderParameter(material, HAIRMAT_PHEOMELANIN_LINK, doc))
			shaders.NotTranslated("a texture in the hair's melanin or pheomelanin is not translated; their values are used."_s);
	}
	else
	{
		const PinInput albedo = HairInput(shaders, material, HAIRMAT_ALBEDO, HAIRMAT_ALBEDO_LINK, true, "Albedo", cinema::Vector(0.1)) iferr_return;
		SetColor(graph, hair, "Color", albedo) iferr_return;
	}
	const PinInput longitudinal = HairInput(shaders, material, HAIRMAT_LONG_ROUGHNESS, HAIRMAT_LONG_ROUGHNESS_LINK, false, "Longitudinal roughness",
		cinema::Vector(0.2)) iferr_return;
	const PinInput azimuthal = HairInput(shaders, material, HAIRMAT_AZIM_ROUGHNESS, HAIRMAT_AZIM_ROUGHNESS_LINK, false, "Azimuthal roughness",
		cinema::Vector(0.2)) iferr_return;
	SetNumber(shaders, hair, "Roughness", longitudinal) iferr_return;
	SetNumber(shaders, hair, "Radial Roughness", azimuthal) iferr_return;
	graph.SetInput(hair, "Coat", 0.0);
	graph.SetInput(hair, "IOR", maxon::Max(1.0, GetFloatParameter(material, HAIRMAT_IOR, 1.55)));
	graph.SetInput(hair, "Offset", OctaneHairOffset(GetFloatParameter(material, HAIRMAT_OFFSET, 0.0)));
	graph.SetInput(hair, "Random Roughness", 0.0);
	NodeOutput surface { hair, "BSDF"_s };

	// Opacity: what is not opaque is transparent.
	if (GetBoolParameter(material, HAIRMAT_USE_OPACITY, true))
	{
		const PinInput opacity = HairInput(shaders, material, HAIRMAT_OPACITY, HAIRMAT_OPACITY_LINK, false, "Opacity", cinema::Vector(1.0)) iferr_return;
		if (opacity.IsTextured() || opacity.Mean() < 1.0)
		{
			const maxon::Int transparent = graph.Add("ShaderNodeBsdfTransparent") iferr_return;
			graph.SetInput(transparent, "Color", cinema::Vector(1.0));
			surface = MixShaders(shaders, NodeOutput { transparent, "BSDF"_s }, surface, opacity) iferr_return;
		}
	}
	// An emission shader adds its light (as on the Octane Material's emission channel).
	if (GetBoolParameter(material, HAIRMAT_USE_EMISSION, true))
	{
		if (cinema::BaseShader* const shader = GetShaderParameter(material, HAIRMAT_EMISSION, doc))
		{
			const OctaneEmission emission = shaders.Emission(shader) iferr_return;
			if (emission.valid)
			{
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
				graph.Link(surface, add, maxon::Int(0)) iferr_return;
				graph.Link(NodeOutput { emit, "Emission"_s }, add, 1) iferr_return;
				surface = NodeOutput { add, "Shader"_s };
			}
		}
	}
	if (!GetBoolParameter(material, HAIRMAT_USE_MATERIAL_LAYER, true))
		return surface;
	return WithMaterialLayer(shaders, GetShaderParameter(material, HAIRMAT_MATERIAL_LAYER, doc), surface);
}

} // namespace cyclesrender
