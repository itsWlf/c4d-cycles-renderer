// SPDX-License-Identifier: Apache-2.0
// Octane's MaterialX Surface material (octane_materialx.h). Reading order: the values the builder calculates with (colours in
// linear Rec.709, as Octane computes), the roughness (a MaterialX roughness is the microfacet's alpha), the normal, the lobes, the
// combining nodes (layer, mix, add, multiply), the collapse of the common stack onto one Principled BSDF, the look-alike of a graph
// that cannot be followed, the surface's own pins. Every rule and fitted number is measured against Octane's render:
// docs/reference/c4d-sdk.md, "Octane", "MaterialX Surface".

#include "c4d.h"

#include "../scene/octane_ids.h"
#include "../scene/parameters.h"
#include "material_export.h"
#include "octane_layers.h"
#include "octane_material.h"
#include "octane_materialx.h"
#include "octane_nodes.h"
#include "octane_pins.h"

namespace cyclesrender
{

namespace
{

// BSDF nodes nested deeper than this are not followed (a loop is found before, by the chain of nodes above).
const maxon::Int MX_DEPTH = 24;

// How many BSDF nodes one graph is built from, a shared one counted each time it is used: a chain in which each node reads the one
// before through two pins would otherwise double with every node.
const maxon::Int MX_BUDGET = 256;

// The first Blender whose Glass BSDF has the inputs Anisotropy, Rotation and Tangent (docs/reference/cycles-nodes.md), as
// MaterialExporter::GetBlenderVersion() gives it.
const maxon::Int32 GLASS_ANISOTROPY_VERSION = 503;

// A colour or a number as the builder calculates with it: in linear Rec.709 (Octane's own space: a multiply of two colours is the
// product there), a constant or a node's output with the constant beside it. A number is a grey.
struct MxColor
{
	cinema::Vector value = cinema::Vector(1.0);
	NodeOutput out;

	maxon::Bool IsTextured() const { return out.IsValid(); }
	maxon::Bool IsGrey() const { return !out.IsValid() && value.x == value.y && value.y == value.z; }
	maxon::Bool Is(maxon::Float64 number) const { return IsGrey() && value.x == number; }
	maxon::Float64 Mean() const { return (value.x + value.y + value.z) / 3.0; }
	static MxColor Of(maxon::Float64 number) { MxColor made; made.value = cinema::Vector(number); return made; }
};

// A lobe's roughness as Blender's: Roughness (the square root of the MaterialX alpha), Anisotropy and Rotation.
struct MxRoughness
{
	PinInput roughness;
	maxon::Float64 anisotropy = 0.0;           // as the Principled BSDF counts it (FromAlpha), always a constant
	maxon::Float64 rotation = 0.0;
	maxon::Bool IsAnisotropic() const { return anisotropy > 0.0; }
};

// Which sockets a node has for the roughness, and by which rule it reads the anisotropy (SetRoughness): the Principled BSDF's, the
// Metallic BSDF's, a Glossy or a Glass BSDF's, or the Roughness alone.
using RoughnessSockets = maxon::Int;
const RoughnessSockets SOCKETS_PRINCIPLED = 0, SOCKETS_METALLIC = 1, SOCKETS_GLOSSY = 2, SOCKETS_GLASS = 3, SOCKETS_PLAIN = 4;

// The common stack read from a graph (Collapse): each part the node that holds it, or nullptr.
struct MxStack
{
	cinema::BaseShader* coat = nullptr;       // a dielectric over the rest
	cinema::BaseShader* specular = nullptr;   // the dielectric over the diffuse
	cinema::BaseShader* sheen = nullptr;
	cinema::BaseShader* metal = nullptr;      // a generalized Schlick mixed in
	cinema::BaseShader* mix = nullptr;        // the mix node that mixes it in
	maxon::Bool metalIsForeground = true;
	cinema::BaseShader* diffuse = nullptr;    // Oren-Nayar or Burley
};

// The plain Oren-Nayar (energy compensation off) at roughness r, as a factor on a Lambertian surface's colour: MaterialX's
// qualitative model with sigma = roughness, A + 0.14 B (measured: Octane's centre of a white ball is A exactly, 0.924, 0.792, 0.693
// and 0.633 at 0.25, 0.5, 0.75 and 1; 0.14 B is the best flat factor across the ball at all four; RMS 0.020 to 0.043). A look-alike.
maxon::Float64 PlainOrenNayar(maxon::Float64 roughness)
{
	const maxon::Float64 s = roughness * roughness;
	return 1.0 - 0.5 * s / (s + 0.33) + 0.14 * 0.45 * s / (s + 0.09);
}

// What a sheen layer keeps of its base: 1 - 0.364 r^1.54 times the sheen's weight and its colour's mean (fitted: Octane takes 0.057
// of the base at a sheen roughness of 0.3 and 0.166 at 0.6, whatever the base's colour).
maxon::Float64 SheenKeeps(maxon::Float64 roughness, maxon::Float64 weight, maxon::Float64 colorMean)
{
	return maxon::Clamp01(1.0 - 0.364 * maxon::Pow(maxon::Clamp01(roughness), 1.54) * maxon::Clamp01(weight) * maxon::Clamp01(colorMean));
}

// The reflectance of a conductor of IOR @p n and extinction @p k at the cosine @p mu of the angle of incidence (Fresnel's formula for
// unpolarised light).
maxon::Float64 ConductorFresnel(maxon::Float64 n, maxon::Float64 k, maxon::Float64 mu)
{
	const maxon::Float64 cos2 = mu * mu;
	const maxon::Float64 sin2 = 1.0 - cos2;
	const maxon::Float64 t0 = n * n - k * k - sin2;
	const maxon::Float64 a2b2 = maxon::Sqrt(t0 * t0 + 4.0 * n * n * k * k);
	const maxon::Float64 t1 = a2b2 + cos2;
	const maxon::Float64 a = maxon::Sqrt(maxon::Max(0.0, 0.5 * (a2b2 + t0)));
	const maxon::Float64 t2 = 2.0 * a * mu;
	const maxon::Float64 rs = (t1 - t2) / (t1 + t2);
	const maxon::Float64 t3 = cos2 * a2b2 + sin2 * sin2;
	const maxon::Float64 t4 = t2 * sin2;
	const maxon::Float64 rp = rs * (t3 - t4) / (t3 + t4);
	return maxon::Clamp01(0.5 * (rp + rs));
}

class MxBuilder
{
public:
	MxBuilder(OctaneShaders& shaders, cinema::BaseMaterial* material)
		: _shaders(shaders), _graph(shaders.GetGraph()), _material(material) { }

	maxon::Result<NodeOutput> Surface();

private:
	// --- values
	maxon::Result<MxColor> Read(const Pins& pins, maxon::Int32 pin, const maxon::Char* name, const cinema::Vector& fallback);
	maxon::Result<MxColor> Times(const MxColor& a, const MxColor& b);
	maxon::Result<PinInput> Rendered(const MxColor& color);
	static PinInput Number(const MxColor& number);
	maxon::Result<NodeOutput> Dimmed(const NodeOutput& shader, const MxColor& factor, const maxon::Char* lobe);
	maxon::Result<NodeOutput> Scaled(const NodeOutput& number, const MxColor& factor);
	maxon::Result<void> ColorTimes(maxon::Int node, const maxon::Char* socket, const MxColor& color, const MxColor& factor);

	// --- roughness and normal
	static void FromAlpha(maxon::Float64 x, maxon::Float64 y, MxRoughness& made);
	maxon::Result<MxRoughness> Alpha(const Pins& pins);
	maxon::Result<void> SetRoughness(maxon::Int node, const MxRoughness& roughness, RoughnessSockets sockets);
	maxon::Result<MxColor> SchlickEnergy(const MxRoughness& roughness);
	maxon::Result<NodeOutput> NormalMap(cinema::BaseShader* node);
	maxon::Result<NodeOutput> Normal(const Pins& pins);
	maxon::Result<void> LinkNormal(maxon::Int node, const NodeOutput& normal, const maxon::Char* socket = "Normal");

	// --- the lobes
	void NameLobe(const Pins& pins, maxon::Int32 type);
	maxon::Result<NodeOutput> Lobe(cinema::BaseShader* shader, maxon::Int32 type, const MxColor& carry);
	maxon::Result<NodeOutput> Diffuse(const Pins& pins, maxon::Int32 type, const MxColor& factor, const NodeOutput& normal);
	maxon::Result<NodeOutput> Subsurface(const Pins& pins, const MxColor& factor, const NodeOutput& normal);
	maxon::Result<NodeOutput> Conductor(const Pins& pins, const MxColor& factor, const NodeOutput& normal);
	maxon::Result<NodeOutput> Schlick(const Pins& pins, const MxColor& weight, const NodeOutput& normal);
	maxon::Result<NodeOutput> Dielectric(const Pins& pins, const MxColor& weight, const MxColor& carry, const NodeOutput& normal);
	maxon::Result<NodeOutput> Glossy(const MxColor& color, const MxRoughness& roughness, const maxon::Char* distribution, const NodeOutput& normal);
	maxon::Result<NodeOutput> SchlickFactor(const Pins& pins, const MxColor& factor, const NodeOutput& normal, MxColor& tint);

	// --- the combining nodes
	maxon::Result<NodeOutput> Build(cinema::BaseShader* shader, const MxColor& carry, maxon::Int depth);
	void NameSheenTexture();
	maxon::Result<NodeOutput> Layer(cinema::BaseShader* shader, const MxColor& carry, maxon::Int depth);
	maxon::Result<NodeOutput> Mix(cinema::BaseShader* shader, const MxColor& carry, maxon::Int depth);
	maxon::Result<NodeOutput> Add(cinema::BaseShader* shader, const MxColor& carry, maxon::Int depth);
	maxon::Result<NodeOutput> Default(const MxColor& carry);

	// --- the collapse
	maxon::Bool ReadStack(cinema::BaseShader* root, MxStack& stack) const;
	maxon::Bool SameInput(const Pins& a, maxon::Int32 pinA, const Pins& b, maxon::Int32 pinB, const cinema::Vector& fallback) const;
	static maxon::Bool SameNormal(const Pins& a, const Pins& b);
	maxon::Bool Collapses(const MxStack& stack, const MxColor& carry);
	maxon::Result<NodeOutput> Collapse(cinema::BaseShader* root, const MxColor& carry);
	maxon::Result<MxColor> MetalKeeps(const MxColor& metallic, const MxRoughness& roughness);

	// --- the look-alike
	void Find(cinema::BaseShader* shader, maxon::Int depth, maxon::BaseArray<cinema::BaseShader*>& seen, cinema::BaseShader*& diffuse,
		cinema::BaseShader*& reflecting) const;
	maxon::Result<NodeOutput> LookAlike(cinema::BaseShader* root);

	OctaneShaders& _shaders;
	NodeGraph& _graph;
	cinema::BaseMaterial* _material;
	cinema::BaseShader* _roundEdges = nullptr;   // the surface's Round Edges shader, on every lobe's normal
	maxon::Int _lobes = 0;                        // the lobes written
	maxon::Int _built = 0;                        // the BSDF nodes Build() took, up to MX_BUDGET
	cinema::BaseShader* _chain[MX_DEPTH + 1] = {};   // the BSDF nodes being built, by their depth
};

//----------------------------------------------------------------------------------------
// Values
//----------------------------------------------------------------------------------------

// The pin's value, replaced by what is linked into it (measured: an RGB Spectrum in a colour, a Float in a mix amount and in an IOR
// replace the value), in linear Rec.709. A link that cannot be translated (named by the walker) leaves the pin's own value.
maxon::Result<MxColor> MxBuilder::Read(const Pins& pins, maxon::Int32 pin, const maxon::Char* name, const cinema::Vector& fallback)
{
	iferr_scope;
	MxColor read;
	read.value = pins.VectorValue(pin, fallback);
	if (cinema::BaseShader* const shader = pins.Link(pin))
	{
		const OctaneValue value = _shaders.EvaluateAt(shader, NodeOutput(), name) iferr_return;
		if (value.valid && value.IsConstant())
			read.value = value.value;
		else if (value.valid)
			read.out = value.out;
	}
	return read;
}

maxon::Result<MxColor> MxBuilder::Times(const MxColor& a, const MxColor& b)
{
	iferr_scope;
	if (b.Is(1.0))
		return a;
	if (a.Is(1.0))
		return b;
	MxColor product;
	product.value = cinema::Vector(a.value.x * b.value.x, a.value.y * b.value.y, a.value.z * b.value.z);
	if (!a.IsTextured() && !b.IsTextured())
		return product;
	const maxon::Int multiply = _graph.Add("ShaderNodeVectorMath") iferr_return;
	_graph.SetProperty(multiply, "operation", "MULTIPLY"_s);
	_graph.SetInput(multiply, "Vector", a.value);
	_graph.SetInput(multiply, "Vector_001", b.value);
	if (a.IsTextured())
	{
		_graph.Link(a.out, multiply, "Vector") iferr_return;
	}
	if (b.IsTextured())
	{
		_graph.Link(b.out, multiply, "Vector_001") iferr_return;
	}
	product.out = NodeOutput { multiply, "Vector"_s };
	return product;
}

// A colour for a colour socket: brought into the render space.
maxon::Result<PinInput> MxBuilder::Rendered(const MxColor& color)
{
	iferr_scope;
	PinInput input;
	input.value = _shaders.Color(color.value);
	if (color.IsTextured())
	{
		input.texture = _shaders.ToRenderSpace(color.out) iferr_return;
	}
	return input;
}

// A number for a number socket: as it is.
PinInput MxBuilder::Number(const MxColor& number)
{
	PinInput input;
	input.value = number.value;
	input.texture = number.out;
	return input;
}

// @p color times @p factor into a colour socket.
maxon::Result<void> MxBuilder::ColorTimes(maxon::Int node, const maxon::Char* socket, const MxColor& color, const MxColor& factor)
{
	iferr_scope;
	const MxColor product = Times(color, factor) iferr_return;
	const PinInput input = Rendered(product) iferr_return;
	return SetColor(_graph, node, socket, input);
}

// @p shader times @p factor where the lobe has no colour to take it: a Mix Shader with nothing. A coloured factor counts by its
// mean, named (measured: gold times (0.5, 0.5, 1) renders (0.496, 0.386, 0.386) in Octane).
maxon::Result<NodeOutput> MxBuilder::Dimmed(const NodeOutput& shader, const MxColor& factor, const maxon::Char* lobe)
{
	if (factor.Is(1.0) || !shader.IsValid())
		return shader;
	if (!factor.IsGrey() && !factor.IsTextured())
	{
		_shaders.NotTranslated(FormatString("a colour multiplied onto @ is not translated (the lobe has no colour of its own); its mean dims the lobe.",
			maxon::String(lobe)));
	}
	return MixShaders(_shaders, NodeOutput(), shader, Number(factor));
}

// A number (a Fresnel term) times @p factor; a colour counts as a Mix Shader's amount does: a constant by its mean, a texture by
// its grey.
maxon::Result<NodeOutput> MxBuilder::Scaled(const NodeOutput& number, const MxColor& factor)
{
	iferr_scope;
	if (factor.Is(1.0))
		return number;
	if (!factor.IsTextured())
		return _shaders.Math("MULTIPLY", number, factor.Mean());
	const NodeOutput grey = _shaders.Gray(factor.out) iferr_return;
	const maxon::Int multiply = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(multiply, "operation", "MULTIPLY"_s);
	_graph.Link(number, multiply, "Value") iferr_return;
	_graph.Link(grey, multiply, "Value_001") iferr_return;
	return NodeOutput { multiply, "Value"_s };
}

//----------------------------------------------------------------------------------------
// Roughness and normal
//----------------------------------------------------------------------------------------

// A constant (alpha x, alpha y) as Blender's Roughness, Anisotropy and Rotation. MaterialX defines alpha x = r^2 / aspect and
// alpha y = r^2 aspect with aspect = sqrt(1 - 0.9 anisotropy), which is the rule of Blender's Principled and Metallic BSDF: so
// Roughness = (alpha x alpha y)^(1/4) and Anisotropy = (1 - alpha y / alpha x) / 0.9, the pair swapped and the Rotation a quarter
// turn when alpha y is the larger. The Glossy and the Glass BSDF have another rule: SetRoughness turns the number into theirs.
// Measured isotropic (mirror balls over a black floor: Blender's Roughness = sqrt(alpha)).
void MxBuilder::FromAlpha(maxon::Float64 x, maxon::Float64 y, MxRoughness& made)
{
	const maxon::Float64 high = maxon::Max(0.0, maxon::Max(x, y));
	const maxon::Float64 low = maxon::Max(0.0, maxon::Min(x, y));
	maxon::Float64 anisotropy = 0.0;
	if (high > 0.0 && low < high)
		anisotropy = maxon::Clamp01((1.0 - low / high) / 0.9);
	const maxon::Float64 aspect = maxon::Sqrt(1.0 - 0.9 * anisotropy);
	made.roughness.value = cinema::Vector(maxon::Clamp01(maxon::Sqrt(high * aspect)));
	made.anisotropy = anisotropy;
	made.rotation = (anisotropy > 0.0 && y > x) ? 0.25 : 0.0;
}

// The roughness pin of a reflecting lobe (a vector: alpha x, alpha y). A roughness_anisotropy node linked into it is read through:
// its roughness is Blender's own (measured: roughness 0.447 is the ball of alpha 0.20), and may be a texture; its anisotropy is
// named, since Octane rendered none from it (measured: 0.5 and 0.8 render as 0, the ball of alpha 0.19). A glossiness_anisotropy
// alike by 1 - glossiness. A roughness_dual gives (r x^2, r y^2) (measured: (0.6, 0.25) renders as the vector (0.36, 0.0625)). Any
// other texture's first number is the alpha.
maxon::Result<MxRoughness> MxBuilder::Alpha(const Pins& pins)
{
	iferr_scope;
	MxRoughness made;
	cinema::BaseShader* const linked = pins.Link(MXB_P_ROUGHNESS);
	if (!linked)
	{
		const cinema::Vector alpha = pins.VectorValue(MXB_P_ROUGHNESS, cinema::Vector(0.05, 0.05, 0.0));
		FromAlpha(alpha.x, alpha.y, made);
		return made;
	}
	const maxon::Int32 type = Pins::GenericType(linked);
	const Pins helper(_shaders, linked);
	if (type == MXT_ROUGHNESS_ANISOTROPY || type == MXT_GLOSSINESS_ANISOTROPY)
	{
		const maxon::Bool glossiness = type == MXT_GLOSSINESS_ANISOTROPY;
		MxColor amount = Read(helper, glossiness ? MXP_GLOSSINESS : MXB_P_ROUGHNESS, "Roughness", cinema::Vector(0.0)) iferr_return;
		if (glossiness)
		{
			amount.value = cinema::Vector(1.0) - amount.value;
			if (amount.IsTextured())
			{
				const maxon::Int invert = _graph.Add("ShaderNodeMath") iferr_return;
				_graph.SetProperty(invert, "operation", "SUBTRACT"_s);
				_graph.SetInput(invert, "Value", 1.0);
				_graph.Link(amount.out, invert, "Value_001") iferr_return;
				amount.out = NodeOutput { invert, "Value"_s };
			}
		}
		if (helper.Link(MXB_P_ANISOTROPY) || helper.Number(MXB_P_ANISOTROPY, 0.0) != 0.0)
			_shaders.NotTranslated("the anisotropy of a roughness_anisotropy or glossiness_anisotropy node is not translated (Octane rendered none from it when "
				"measured); the lobe is isotropic."_s);
		made.roughness = Number(amount);
		return made;
	}
	if (type == MXT_ROUGHNESS_DUAL && !helper.Link(MXB_P_ROUGHNESS))
	{
		const cinema::Vector r = helper.VectorValue(MXB_P_ROUGHNESS, cinema::Vector(0.0));
		FromAlpha(r.x * r.x, r.y * r.y, made);
		return made;
	}
	const OctaneValue value = _shaders.EvaluateAt(linked, NodeOutput(), "Roughness") iferr_return;
	if (!value.valid)
	{
		const cinema::Vector alpha = pins.VectorValue(MXB_P_ROUGHNESS, cinema::Vector(0.05, 0.05, 0.0));
		FromAlpha(alpha.x, alpha.y, made);
		return made;
	}
	if (value.IsConstant())
	{
		// A float is a grey: (alpha, alpha); a vector2 (alpha x, alpha y, 0).
		FromAlpha(value.value.x, value.value.z == value.value.x ? value.value.y : (value.value.y > 0.0 ? value.value.y : value.value.x), made);
		return made;
	}
	const maxon::Int separate = _graph.Add("ShaderNodeSeparateXYZ") iferr_return;
	_graph.Link(value.out, separate, "Vector") iferr_return;
	const maxon::Int root = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(root, "operation", "SQRT"_s);
	_graph.Link(NodeOutput { separate, "X"_s }, root, "Value") iferr_return;
	made.roughness.value = cinema::Vector(0.5);
	made.roughness.texture = NodeOutput { root, "Value"_s };
	return made;
}

// The roughness into a node's sockets. The Glossy and the Glass BSDF read a negative Anisotropy a as alpha x = r^2 / (1 + a) and
// alpha y = r^2 (1 + a) (Cycles' source), so a = aspect - 1 gives the two alphas of FromAlpha at the same Roughness and Rotation:
// alpha (0.4, 0.1) is Roughness 0.447 and an aspect of 0.5, so -0.5: 0.2 / 0.5 and 0.2 x 0.5.
maxon::Result<void> MxBuilder::SetRoughness(maxon::Int node, const MxRoughness& roughness, RoughnessSockets sockets)
{
	iferr_scope;
	SetNumber(_shaders, node, "Roughness", roughness.roughness) iferr_return;
	if (!roughness.IsAnisotropic())
		return maxon::OK;
	if (sockets == SOCKETS_PLAIN)
	{
		_shaders.NotTranslated("the anisotropy of a MaterialX BSDF node that only transmits is not translated (Blender's Refraction BSDF has none); it is equally "
			"rough in both directions."_s);
		return maxon::OK;
	}
	const maxon::Int32 blender = _shaders.GetExporter().GetBlenderVersion();
	if (sockets == SOCKETS_GLASS && blender != 0 && blender < GLASS_ANISOTROPY_VERSION)
	{
		_shaders.NotTranslated("the anisotropy of a MaterialX dielectric in mode \"RT\" is not translated (Blender's Glass BSDF has none before Blender 5.3); it is "
			"equally rough in both directions."_s);
		return maxon::OK;
	}
	const maxon::Bool principled = sockets == SOCKETS_PRINCIPLED;
	maxon::Float64 anisotropy = roughness.anisotropy;
	if (sockets == SOCKETS_GLOSSY || sockets == SOCKETS_GLASS)
		anisotropy = maxon::Sqrt(1.0 - 0.9 * roughness.anisotropy) - 1.0;
	_graph.SetInput(node, principled ? "Anisotropic" : "Anisotropy", anisotropy);
	_graph.SetInput(node, principled ? "Anisotropic Rotation" : "Rotation", roughness.rotation);
	// Alpha x blurs along U (measured in Octane): the tangent of the UV map.
	const maxon::Int tangent = _graph.Add("ShaderNodeTangent") iferr_return;
	_graph.SetProperty(tangent, "direction_type", "UV_MAP"_s);
	_graph.Link(NodeOutput { tangent, "Tangent"_s }, node, "Tangent") iferr_return;
	return maxon::OK;
}

// What Octane's generalized Schlick BSDF keeps of its light when rough: 1 - 0.42 alpha^1.6, alpha the geometric mean of alpha x and
// alpha y, which is Blender's roughness squared (measured on white mirror balls under the white sky: the mirrored sky renders 0.99,
// 0.97, 0.94, 0.86, 0.75 and 0.58 at alpha 0.1, 0.2, 0.3, 0.5, 0.7 and 1, and 0.98 at (0.5, 0.05); a multiscatter GGX keeps 1, a
// plain GGX 0.84 at alpha 0.3). The lobe is Multiscatter GGX dimmed by it.
maxon::Result<MxColor> MxBuilder::SchlickEnergy(const MxRoughness& roughness)
{
	iferr_scope;
	MxColor energy = MxColor::Of(1.0 - 0.42 * maxon::Pow(maxon::Clamp01(roughness.roughness.Mean()), 3.2));
	if (roughness.roughness.IsTextured())
	{
		const NodeOutput power = _shaders.Math("POWER", roughness.roughness.texture, 3.2) iferr_return;
		const maxon::Int keep = _graph.Add("ShaderNodeMath") iferr_return;
		_graph.SetProperty(keep, "operation", "MULTIPLY_ADD"_s);
		_graph.Link(power, keep, "Value") iferr_return;
		_graph.SetInput(keep, "Value_001", -0.42);
		_graph.SetInput(keep, "Value_002", 1.0);
		energy.out = NodeOutput { keep, "Value"_s };
	}
	return energy;
}

// A MaterialX normalmap node as Blender's Normal Map in tangent space on the UV map (measured on a mirror plane: red tilts the
// normal towards +U, green up; the scale is its strength, (0, 0) is flat, a negative y flips green).
maxon::Result<NodeOutput> MxBuilder::NormalMap(cinema::BaseShader* node)
{
	iferr_scope;
	const Pins pins(_shaders, node);
	const cinema::Vector scale = pins.VectorValue(MXP_SCALE, cinema::Vector(1.0, 1.0, 0.0));
	if (pins.Link(MXP_SCALE))
		_shaders.NotTranslated("a texture in a normalmap's scale is not translated; its value is used."_s);
	if (scale.x == 0.0 && scale.y == 0.0)
		return NodeOutput();
	if (maxon::Abs(maxon::Abs(scale.x) - maxon::Abs(scale.y)) > 1e-6 || scale.x < 0.0)
		_shaders.NotTranslated("a normalmap's scale that differs along U and V (or is negative along U) is not translated; its U scale is the strength."_s);
	NodeOutput color;
	if (cinema::BaseShader* const linked = pins.Link(MXP_IN))
	{
		color = _shaders.Translate(linked, false, "Normal", true) iferr_return;
	}
	if (!color.IsValid())
	{
		const cinema::Vector constant = pins.VectorValue(MXP_IN, cinema::Vector(0.5, 0.5, 1.0));
		if (constant == cinema::Vector(0.5, 0.5, 1.0))
			return NodeOutput();
		color = _shaders.Constant(constant) iferr_return;
	}
	if (scale.y < 0.0)
	{
		const maxon::Int flip = _graph.Add("ShaderNodeVectorMath") iferr_return;
		_graph.SetProperty(flip, "operation", "MULTIPLY_ADD"_s);
		_graph.Link(color, flip, "Vector") iferr_return;
		_graph.SetInput(flip, "Vector_001", cinema::Vector(1.0, -1.0, 1.0));
		_graph.SetInput(flip, "Vector_002", cinema::Vector(0.0, 1.0, 0.0));
		color = NodeOutput { flip, "Vector"_s };
	}
	const maxon::Int map = _graph.Add("ShaderNodeNormalMap") iferr_return;
	_graph.SetProperty(map, "space", "TANGENT"_s);
	_graph.SetInput(map, "Strength", maxon::Abs(scale.x));
	_graph.Link(color, map, "Color") iferr_return;
	return NodeOutput { map, "Normal"_s };
}

// A lobe's shading normal: its Normal pin (a MaterialX normalmap node, or one of Octane's own normal textures), its Bump (a height
// in metres, as the Octane Material's; untested on a MaterialX lobe) on top, and the surface's Round Edges. Invalid: the surface's.
maxon::Result<NodeOutput> MxBuilder::Normal(const Pins& pins)
{
	iferr_scope;
	NodeOutput normal;
	if (cinema::BaseShader* const linked = pins.Link(MXB_P_NORMAL))
	{
		if (Pins::GenericType(linked) == MXT_NORMALMAP)
		{
			normal = NormalMap(linked) iferr_return;
		}
		else
		{
			const NodeOutput texture = _shaders.Translate(linked, false, "Normal", true) iferr_return;
			if (texture.IsValid())
			{
				const maxon::Int map = _graph.Add("ShaderNodeNormalMap") iferr_return;
				_graph.SetProperty(map, "space", "TANGENT"_s);
				_graph.SetInput(map, "Strength", 1.0);
				_graph.Link(texture, map, "Color") iferr_return;
				normal = NodeOutput { map, "Normal"_s };
			}
		}
	}
	if (cinema::BaseShader* const linked = pins.Link(MXB_P_BUMP))
	{
		const NodeOutput texture = _shaders.Translate(linked, false, "Bump") iferr_return;
		if (texture.IsValid())
		{
			const maxon::Int bump = _graph.Add("ShaderNodeBump") iferr_return;
			_graph.SetInput(bump, "Strength", 1.0);
			_graph.SetInput(bump, "Distance", pins.Number(MXB_P_BUMP_HEIGHT, 0.001));
			_graph.Link(texture, bump, "Height") iferr_return;
			if (normal.IsValid())
			{
				_graph.Link(normal, bump, "Normal") iferr_return;
			}
			normal = NodeOutput { bump, "Normal"_s };
		}
	}
	if (_roundEdges)
	{
		const NodeOutput rounded = _shaders.RoundEdges(_roundEdges, normal) iferr_return;
		if (rounded.IsValid())
			normal = rounded;
	}
	return normal;
}

maxon::Result<void> MxBuilder::LinkNormal(maxon::Int node, const NodeOutput& normal, const maxon::Char* socket)
{
	iferr_scope;
	if (normal.IsValid())
	{
		_graph.Link(normal, node, socket) iferr_return;
	}
	return maxon::OK;
}

//----------------------------------------------------------------------------------------
// The lobes
//----------------------------------------------------------------------------------------

// Names what of a lobe is not translated: thin film (Octane's interference colours are not Blender's: a film of 500 nm on gold
// renders (0.75, 0.31, 0.17) in Octane and (0.89, 0.80, 0.19) in Blender, on a dielectric the hues are opposite: no look-alike),
// retro-reflection, a tangent, the lobe switched off.
void MxBuilder::NameLobe(const Pins& pins, maxon::Int32 type)
{
	const maxon::Bool reflecting = type == MXB_DIELECTRIC || type == MXB_CONDUCTOR || type == MXB_SCHLICK;
	if (reflecting && (pins.Number(MXB_P_FILM_THICKNESS, 0.0) > 0.0 || pins.Link(MXB_P_FILM_THICKNESS)))
		_shaders.NotTranslated("the thin film of a MaterialX BSDF node is not translated (Octane's interference colours are not Blender's); the lobe renders without it."_s);
	if (reflecting && pins.Switch(MXB_P_RETRO_REFLECTIVE, false))
		_shaders.NotTranslated("\"Retro-reflective\" of a MaterialX BSDF node is not translated."_s);
	if (reflecting && pins.Link(MXB_P_TANGENT))
		_shaders.NotTranslated("the tangent of a MaterialX BSDF node is not translated; the UV map's direction is used."_s);
	if (!pins.Switch(MXB_P_ENABLED, true))
		_shaders.NotTranslated("a MaterialX BSDF node switched off (\"Enabled\") is not translated; it renders as if on."_s);
}

maxon::Result<NodeOutput> MxBuilder::Lobe(cinema::BaseShader* shader, maxon::Int32 type, const MxColor& carry)
{
	iferr_scope;
	const Pins pins(_shaders, shader);
	NameLobe(pins, type);
	// The layer weight scales the lobe (measured: 0.5 halves a diffuse, a translucent, a sheen, a dielectric's reflection, a conductor).
	const MxColor weight = Read(pins, MXB_P_WEIGHT, "Layer weight", cinema::Vector(1.0)) iferr_return;
	const NodeOutput normal = Normal(pins) iferr_return;
	++_lobes;
	if (type == MXB_DIELECTRIC)
		return Dielectric(pins, weight, carry, normal);
	const MxColor factor = Times(weight, carry) iferr_return;
	switch (type)
	{
		case MXB_OREN_NAYAR:
		case MXB_BURLEY: return Diffuse(pins, type, factor, normal);
		case MXB_SUBSURFACE: return Subsurface(pins, factor, normal);
		case MXB_CONDUCTOR: return Conductor(pins, factor, normal);
		case MXB_SCHLICK: return Schlick(pins, factor, normal);
		default: break;
	}
	// Translucent (exact: white 0.0003, a colour on a ball 0.017) and sheen: Blender's Microfiber for both modes ("zeltner" exact,
	// RMS 0.004 to 0.009; "conty_kulla", the default, a look-alike good from roughness 0.3 to 0.7; Blender's Ashikhmin is worse).
	const maxon::Bool sheen = type == MXB_SHEEN;
	const maxon::Int node = _graph.Add(sheen ? "ShaderNodeBsdfSheen" : "ShaderNodeBsdfTranslucent") iferr_return;
	const MxColor color = Read(pins, MXB_P_COLOR, "Color", cinema::Vector(1.0)) iferr_return;
	ColorTimes(node, "Color", color, factor) iferr_return;
	if (sheen)
	{
		_graph.SetProperty(node, "distribution", "MICROFIBER"_s);
		const MxColor roughness = Read(pins, MXB_P_ROUGHNESS, "Roughness", cinema::Vector(0.3)) iferr_return;
		SetNumber(_shaders, node, "Roughness", Number(roughness)) iferr_return;
	}
	LinkNormal(node, normal) iferr_return;
	return NodeOutput { node, "BSDF"_s };
}

// Oren-Nayar and Burley as Blender's Diffuse BSDF: at roughness 0 exact (0.0005); Oren-Nayar with energy compensation as the Diffuse
// BSDF's own roughness (white at 1: 0.0012; a grey of 0.5: 0.439 in Octane and on Blender 5.3, 0.414 on Blender 5.0 to 5.2); without
// it (the default) darkened by PlainOrenNayar (a look-alike); Burley as a Lambert (a look-alike within 0.018, RMS to 0.035).
maxon::Result<NodeOutput> MxBuilder::Diffuse(const Pins& pins, maxon::Int32 type, const MxColor& factor, const NodeOutput& normal)
{
	iferr_scope;
	const maxon::Int node = _graph.Add("ShaderNodeBsdfDiffuse") iferr_return;
	MxColor scale = factor;
	_graph.SetInput(node, "Roughness", 0.0);
	if (type == MXB_OREN_NAYAR)
	{
		const MxColor roughness = Read(pins, MXB_P_ROUGHNESS, "Roughness", cinema::Vector(0.0)) iferr_return;
		if (pins.Switch(MXB_P_ENERGY_COMPENSATION, false))
		{
			SetNumber(_shaders, node, "Roughness", Number(roughness)) iferr_return;
		}
		else
		{
			if (roughness.IsTextured())
				_shaders.NotTranslated("a texture in the roughness of an Oren-Nayar BSDF without energy compensation is not translated; its value darkens the colour."_s);
			scale = Times(factor, MxColor::Of(PlainOrenNayar(maxon::Clamp01(roughness.Mean())))) iferr_return;
		}
	}
	const MxColor color = Read(pins, MXB_P_COLOR, "Color", cinema::Vector(0.18)) iferr_return;
	ColorTimes(node, "Color", color, scale) iferr_return;
	LinkNormal(node, normal) iferr_return;
	return NodeOutput { node, "BSDF"_s };
}

// Subsurface as Blender's Subsurface Scattering (Random Walk), a look-alike: the radius in metres at a scale of 1 (a radius of 1 on
// a ball of 84 cm glows through in both), and the colour 0.55 (1 - (1 - c)^2.3) per channel, fitted on 12 balls (colour 0.2 to 1 at
// radii of 1 m, 10 cm and 1 cm: centres within 0.048; without it a white of 1 cm is 0.43 off, since Octane's walk ends early and
// darkens a light colour at a short radius).
maxon::Result<NodeOutput> MxBuilder::Subsurface(const Pins& pins, const MxColor& factor, const NodeOutput& normal)
{
	iferr_scope;
	_shaders.NotTranslated("its MaterialX subsurface BSDF is translated as a look-alike (Blender's Random Walk with a fitted colour)."_s);
	const maxon::Int node = _graph.Add("ShaderNodeSubsurfaceScattering") iferr_return;
	_graph.SetProperty(node, "falloff", "RANDOM_WALK"_s);
	MxColor color = Read(pins, MXB_P_COLOR, "Color", cinema::Vector(0.18)) iferr_return;
	const auto fitted = [](maxon::Float64 c) { return 0.55 * (1.0 - maxon::Pow(1.0 - maxon::Clamp01(c), 2.3)); };
	color.value = cinema::Vector(fitted(color.value.x), fitted(color.value.y), fitted(color.value.z));
	if (color.IsTextured())
	{
		const maxon::Int rest = _graph.Add("ShaderNodeVectorMath") iferr_return;
		_graph.SetProperty(rest, "operation", "SUBTRACT"_s);
		_graph.SetInput(rest, "Vector", cinema::Vector(1.0));
		_graph.Link(color.out, rest, "Vector_001") iferr_return;
		const maxon::Int floor = _graph.Add("ShaderNodeVectorMath") iferr_return;
		_graph.SetProperty(floor, "operation", "MAXIMUM"_s);
		_graph.Link(NodeOutput { rest, "Vector"_s }, floor, "Vector") iferr_return;
		_graph.SetInput(floor, "Vector_001", cinema::Vector(0.0));
		const maxon::Int power = _graph.Add("ShaderNodeVectorMath") iferr_return;
		_graph.SetProperty(power, "operation", "POWER"_s);
		_graph.Link(NodeOutput { floor, "Vector"_s }, power, "Vector") iferr_return;
		_graph.SetInput(power, "Vector_001", cinema::Vector(2.3));
		const maxon::Int scale = _graph.Add("ShaderNodeVectorMath") iferr_return;
		_graph.SetProperty(scale, "operation", "MULTIPLY_ADD"_s);
		_graph.Link(NodeOutput { power, "Vector"_s }, scale, "Vector") iferr_return;
		_graph.SetInput(scale, "Vector_001", cinema::Vector(-0.55));
		_graph.SetInput(scale, "Vector_002", cinema::Vector(0.55));
		color.out = NodeOutput { scale, "Vector"_s };
	}
	ColorTimes(node, "Color", color, factor) iferr_return;
	const cinema::Vector radius = pins.VectorValue(MXB_P_RADIUS, cinema::Vector(1.0));
	pins.NameLink(MXB_P_RADIUS, "a texture in the radius of a MaterialX subsurface BSDF is not translated; its value is used."_s);
	_graph.SetInput(node, "Radius", cinema::Vector(maxon::Max(0.0, radius.x), maxon::Max(0.0, radius.y), maxon::Max(0.0, radius.z)));
	_graph.SetInput(node, "Scale", 1.0);
	_graph.SetInput(node, "IOR", 1.5);
	_graph.SetInput(node, "Roughness", 1.0);
	_graph.SetInput(node, "Anisotropy", maxon::ClampValue(pins.Number(MXB_P_ANISOTROPY, 0.0), 0.0, 0.9));
	LinkNormal(node, normal) iferr_return;
	return NodeOutput { node, "BSSRDF"_s };
}

// The conductor as Blender's Metallic BSDF. In a document that renders in linear Rec.709 "Physical Conductor" with the same IOR and
// extinction. In any other render space (ACEScg) Blender would take the three numbers per channel of that space (measured: gold
// renders (1.095, 0.757, 0.308) seen in Rec.709): there the conductor's colour is computed here in Rec.709 from Fresnel's formula,
// face on and at 82 degrees, and given as "F82 Tint" (Base Color and Edge Tint). Its shape is exact (RMS 0.004 on a gold ball); its
// colour is Octane's own: Octane's gold is (0.986, 0.764, 0.366) face on, Fresnel's formula gives (0.944, 0.776, 0.373). It keeps its
// energy when rough (Multiscatter GGX), where a coloured one deepens its colour in Blender (known).
maxon::Result<NodeOutput> MxBuilder::Conductor(const Pins& pins, const MxColor& factor, const NodeOutput& normal)
{
	iferr_scope;
	const maxon::Int node = _graph.Add("ShaderNodeBsdfMetallic") iferr_return;
	_graph.SetProperty(node, "distribution", "MULTI_GGX"_s);
	const cinema::Vector ior = pins.VectorValue(MXB_P_IOR, cinema::Vector(0.183, 0.421, 1.373));
	const cinema::Vector extinction = pins.VectorValue(MXB_P_EXTINCTION, cinema::Vector(3.424, 2.346, 1.77));
	pins.NameLink(MXB_P_IOR, "a texture in the IOR of a MaterialX conductor BSDF is not translated; its value is used."_s);
	pins.NameLink(MXB_P_EXTINCTION, "a texture in the extinction of a MaterialX conductor BSDF is not translated; its value is used."_s);
	const maxon::Bool rec709 = _shaders.Color(cinema::Vector(1.0, 0.0, 0.0)) == cinema::Vector(1.0, 0.0, 0.0) &&
		_shaders.Color(cinema::Vector(0.0, 1.0, 0.0)) == cinema::Vector(0.0, 1.0, 0.0);
	if (rec709)
	{
		_graph.SetProperty(node, "fresnel_type", "PHYSICAL_CONDUCTOR"_s);
		_graph.SetInput(node, "IOR", ior);
		_graph.SetInput(node, "Extinction", extinction);
	}
	else
	{
		_graph.SetProperty(node, "fresnel_type", "F82"_s);
		cinema::Vector base, tint;
		for (maxon::Int i = 0; i < 3; ++i)
		{
			const maxon::Float64 f0 = ConductorFresnel(maxon::Max(0.0, ior[i]), maxon::Max(0.0, extinction[i]), 1.0);
			const maxon::Float64 f82 = ConductorFresnel(maxon::Max(0.0, ior[i]), maxon::Max(0.0, extinction[i]), 1.0 / 7.0);
			// Blender's F82 Tint: the reflectance at 82 degrees is the edge tint times Schlick's term of the base colour there.
			const maxon::Float64 schlick = f0 + (1.0 - f0) * maxon::Pow(6.0 / 7.0, 5.0);
			base[i] = f0;
			tint[i] = schlick > 0.0 ? maxon::Clamp01(f82 / schlick) : 1.0;
		}
		_graph.SetInput(node, "Base Color", _shaders.Color(base));
		_graph.SetInput(node, "Edge Tint", _shaders.Color(tint));
	}
	const MxRoughness roughness = Alpha(pins) iferr_return;
	SetRoughness(node, roughness, SOCKETS_METALLIC) iferr_return;
	LinkNormal(node, normal) iferr_return;
	return Dimmed(NodeOutput { node, "BSDF"_s }, factor, "a conductor BSDF");
}

maxon::Result<NodeOutput> MxBuilder::Glossy(const MxColor& color, const MxRoughness& roughness, const maxon::Char* distribution, const NodeOutput& normal)
{
	iferr_scope;
	const maxon::Int node = _graph.Add("ShaderNodeBsdfAnisotropic") iferr_return;
	_graph.SetProperty(node, "distribution", maxon::String(distribution));
	const PinInput input = Rendered(color) iferr_return;
	SetColor(_graph, node, "Color", input) iferr_return;
	SetRoughness(node, roughness, SOCKETS_GLOSSY) iferr_return;
	LinkNormal(node, normal) iferr_return;
	return NodeOutput { node, "BSDF"_s };
}

// Schlick's term of a generalized Schlick BSDF in nodes: F = Color0 + (Color90 - Color0) (1 - cos)^exponent on the colours' means
// (Layer Weight's Facing at a blend of 0.5 is 1 - cos), times the grey part of @p factor. @p tint: the colour the reflection keeps
// (Color0 over its mean, and the coloured part of @p factor). Measured: exponent 2 0.0002, RMS 0.009; Color90 black 0.0002.
maxon::Result<NodeOutput> MxBuilder::SchlickFactor(const Pins& pins, const MxColor& factor, const NodeOutput& normal, MxColor& tint)
{
	iferr_scope;
	const cinema::Vector color0 = pins.VectorValue(MXB_P_COLOR0, cinema::Vector(1.0));
	const cinema::Vector color90 = pins.VectorValue(MXB_P_COLOR90, cinema::Vector(1.0));
	if (pins.Link(MXB_P_COLOR0) || pins.Link(MXB_P_COLOR90) || pins.Link(MXB_P_EXPONENT))
		_shaders.NotTranslated("a texture in Color0, Color90 or the exponent of a generalized Schlick BSDF with its own Color90 or exponent, or as a layer or with "
			"transmission, is not translated; the values are used."_s);
	const maxon::Float64 f0 = (color0.x + color0.y + color0.z) / 3.0;
	const maxon::Float64 f90 = (color90.x + color90.y + color90.z) / 3.0;
	tint = MxColor();
	if (f0 > 0.0)
		tint.value = color0 * (1.0 / f0);
	else if (f90 > 0.0)
		tint.value = color90 * (1.0 / f90);
	const maxon::Int facing = _graph.Add("ShaderNodeLayerWeight") iferr_return;
	_graph.SetInput(facing, "Blend", 0.5);
	LinkNormal(facing, normal) iferr_return;
	const NodeOutput power = _shaders.Math("POWER", NodeOutput { facing, "Facing"_s }, maxon::Max(0.0, pins.Number(MXB_P_EXPONENT, 5.0))) iferr_return;
	const maxon::Int term = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(term, "operation", "MULTIPLY_ADD"_s);
	_graph.Link(power, term, "Value") iferr_return;
	_graph.SetInput(term, "Value_001", f90 - f0);
	_graph.SetInput(term, "Value_002", f0);
	NodeOutput out { term, "Value"_s };
	if (factor.IsGrey())
	{
		if (!factor.Is(1.0))
		{
			out = _shaders.Math("MULTIPLY", out, factor.value.x) iferr_return;
		}
	}
	else
	{
		tint = Times(tint, factor) iferr_return;
	}
	return out;
}

// The generalized Schlick BSDF:
// - mode R with a white Color90 and the exponent 5: Blender's Metallic BSDF as "F82 Tint", Color0 the base colour and Color82 the
//   edge tint (exact: a metal 0.0025, with Color82 0.002), Multiscatter GGX dimmed by SchlickEnergy (Octane's Schlick darkens with
//   roughness, less than a plain GGX);
// - mode R otherwise: a Glossy BSDF weighted by Schlick's term in nodes;
// - modes T and RT (Octane renders both alike, without the reflection): a Refraction BSDF times one minus Schlick's term, at the
//   IOR whose reflection face on is Color0 (a look-alike: RMS 0.042).
maxon::Result<NodeOutput> MxBuilder::Schlick(const Pins& pins, const MxColor& weight, const NodeOutput& normal)
{
	iferr_scope;
	const maxon::String mode = pins.Text(MXB_P_SCATTER_MODE, "R"_s);
	const MxRoughness roughness = Alpha(pins) iferr_return;
	MxColor factor = weight;
	if (mode == "R"_s)
	{
		const MxColor energy = SchlickEnergy(roughness) iferr_return;
		factor = Times(weight, energy) iferr_return;
	}
	const maxon::Bool plain = !pins.Link(MXB_P_COLOR90) && !pins.Link(MXB_P_EXPONENT) && pins.VectorValue(MXB_P_COLOR90, cinema::Vector(1.0)) == cinema::Vector(1.0) &&
		maxon::Abs(pins.Number(MXB_P_EXPONENT, 5.0) - 5.0) < 1e-6;
	if (mode == "R"_s && plain)
	{
		const maxon::Int node = _graph.Add("ShaderNodeBsdfMetallic") iferr_return;
		_graph.SetProperty(node, "fresnel_type", "F82"_s);
		_graph.SetProperty(node, "distribution", "MULTI_GGX"_s);
		const MxColor color0 = Read(pins, MXB_P_COLOR0, "Color0", cinema::Vector(1.0)) iferr_return;
		const MxColor color82 = Read(pins, MXB_P_COLOR82, "Color82", cinema::Vector(1.0)) iferr_return;
		// A grey factor dims the whole lobe; a coloured one goes into its colours.
		const maxon::Bool dim = factor.IsGrey();
		ColorTimes(node, "Base Color", color0, dim ? MxColor() : factor) iferr_return;
		ColorTimes(node, "Edge Tint", color82, dim ? MxColor() : factor) iferr_return;
		SetRoughness(node, roughness, SOCKETS_METALLIC) iferr_return;
		LinkNormal(node, normal) iferr_return;
		const NodeOutput out { node, "BSDF"_s };
		if (dim)
			return Dimmed(out, factor, "a generalized Schlick BSDF");
		return out;
	}
	MxColor tint;
	if (mode == "R"_s)
	{
		const NodeOutput term = SchlickFactor(pins, factor, normal, tint) iferr_return;
		const NodeOutput glossy = Glossy(tint, roughness, "MULTI_GGX", normal) iferr_return;
		PinInput by;
		by.value = cinema::Vector(0.5);
		by.texture = term;
		return MixShaders(_shaders, NodeOutput(), glossy, by);
	}
	// Transmission: the refraction times one minus the term (the term at a factor of 1; the factor goes into the colour).
	const NodeOutput term = SchlickFactor(pins, MxColor(), normal, tint) iferr_return;
	const cinema::Vector color0 = pins.VectorValue(MXB_P_COLOR0, cinema::Vector(1.0));
	const maxon::Float64 root = maxon::Sqrt(maxon::ClampValue((color0.x + color0.y + color0.z) / 3.0, 0.0, 0.98));
	const maxon::Int node = _graph.Add("ShaderNodeBsdfRefraction") iferr_return;
	_graph.SetProperty(node, "distribution", "GGX"_s);
	ColorTimes(node, "Color", MxColor(), factor) iferr_return;
	_graph.SetInput(node, "IOR", (1.0 + root) / (1.0 - root));
	SetRoughness(node, roughness, SOCKETS_PLAIN) iferr_return;
	LinkNormal(node, normal) iferr_return;
	PinInput by;
	by.value = cinema::Vector(0.5);
	by.texture = term;
	return MixShaders(_shaders, NodeOutput { node, "BSDF"_s }, NodeOutput(), by);
}

// The dielectric BSDF by its scatter mode:
// - "R" (the default), alone: a Principled BSDF with a black base, its IOR, tint and roughness, the Specular IOR Level 0.5 times
//   the weight (exact: smooth 0.0001, RMS 0.008; alpha 0.3 RMS 0.010; a Glossy BSDF mixed by the Fresnel node is 0.041 off there); a
//   texture in the weight goes into the level too, since a black Specular Tint keeps the reflection at grazing angles (Cycles' source);
// - "RT": a Glass BSDF (Multiscatter GGX), the tint its colour (each crossing tints by the tint itself, as Blender's glass: a grey of
//   0.5 lets 0.265 through a ball, Blender 0.254; a saturated tint differs, Octane being spectral);
// - "T": a Refraction BSDF of the tint.
maxon::Result<NodeOutput> MxBuilder::Dielectric(const Pins& pins, const MxColor& weight, const MxColor& carry, const NodeOutput& normal)
{
	iferr_scope;
	const maxon::String mode = pins.Text(MXB_P_SCATTER_MODE, "R"_s);
	const maxon::Bool masked = mode == "R"_s && weight.IsTextured();
	MxColor factor = carry;
	if (!masked)
	{
		factor = Times(weight, carry) iferr_return;
	}
	const MxColor tint = Read(pins, MXB_P_TINT, "Tint", cinema::Vector(1.0)) iferr_return;
	const MxColor ior = Read(pins, MXB_P_IOR, "IOR", cinema::Vector(1.5)) iferr_return;
	const MxRoughness roughness = Alpha(pins) iferr_return;
	if (mode == "R"_s)
	{
		const maxon::Int node = _graph.Add("ShaderNodeBsdfPrincipled") iferr_return;
		_graph.SetInput(node, "Base Color", cinema::Vector(0.0));
		SetNumber(_shaders, node, "IOR", Number(ior)) iferr_return;
		SetRoughness(node, roughness, SOCKETS_PRINCIPLED) iferr_return;
		const maxon::Bool dim = factor.IsGrey();
		const maxon::Float64 level = 0.5 * (dim ? maxon::Clamp01(factor.value.x) : 1.0);
		if (masked)
		{
			SetNumber(_shaders, node, "Specular IOR Level", Number(weight), level) iferr_return;
		}
		else
		{
			_graph.SetInput(node, "Specular IOR Level", level);
		}
		ColorTimes(node, "Specular Tint", tint, dim ? MxColor() : factor) iferr_return;
		LinkNormal(node, normal) iferr_return;
		return NodeOutput { node, "BSDF"_s };
	}
	const maxon::Bool glass = mode == "RT"_s;
	const maxon::Int node = _graph.Add(glass ? "ShaderNodeBsdfGlass" : "ShaderNodeBsdfRefraction") iferr_return;
	_graph.SetProperty(node, "distribution", glass ? "MULTI_GGX"_s : "GGX"_s);
	ColorTimes(node, "Color", tint, factor) iferr_return;
	SetNumber(_shaders, node, "IOR", Number(ior)) iferr_return;
	SetRoughness(node, roughness, glass ? SOCKETS_GLASS : SOCKETS_PLAIN) iferr_return;
	LinkNormal(node, normal) iferr_return;
	return NodeOutput { node, "BSDF"_s };
}

//----------------------------------------------------------------------------------------
// The combining nodes
//----------------------------------------------------------------------------------------

// Octane's default grey of 0.7, which an empty mix input renders (measured), times what is carried.
maxon::Result<NodeOutput> MxBuilder::Default(const MxColor& carry)
{
	iferr_scope;
	const maxon::Int diffuse = _graph.Add("ShaderNodeBsdfDiffuse") iferr_return;
	++_lobes;
	ColorTimes(diffuse, "Color", MxColor::Of(0.7), carry) iferr_return;
	return NodeOutput { diffuse, "BSDF"_s };
}

// One node of the BSDF graph with what the multiply nodes above carry down (@p carry); invalid: nothing (no light from it).
maxon::Result<NodeOutput> MxBuilder::Build(cinema::BaseShader* shader, const MxColor& carry, maxon::Int depth)
{
	iferr_scope;
	if (!shader)
		return NodeOutput();
	if (depth > MX_DEPTH)
	{
		_shaders.NotTranslated("its MaterialX BSDF nodes are nested too deeply; the deeper ones are left out."_s);
		return NodeOutput();
	}
	for (maxon::Int above = 0; above < depth; ++above)
	{
		if (_chain[above] == shader)
		{
			_shaders.NotTranslated("its MaterialX BSDF nodes form a loop (a node is linked into one of the nodes below it); the link that closes the loop is left out."_s);
			return NodeOutput();
		}
	}
	if (_built >= MX_BUDGET)
	{
		_shaders.NotTranslated(FormatString("its MaterialX BSDF graph uses more than @ nodes (a shared one counts each time it is used); the rest are left out.",
			MX_BUDGET));
		return NodeOutput();
	}
	++_built;
	_chain[depth] = shader;
	const maxon::Int32 type = Pins::GenericType(shader);
	NodeGraph::LabelScope scope(_graph, shader->GetName());
	switch (type)
	{
		case MXB_LAYER: return Layer(shader, carry, depth);
		case MXB_MIX: return Mix(shader, carry, depth);
		case MXB_ADD: return Add(shader, carry, depth);
		case MXB_MULTIPLY:
		{
			// Every lobe below times the factor (measured: a white diffuse times (0.2, 0.4, 0.6) renders that colour, a layer of a
			// dielectric over white times it too, the reflection tinted with it): carried down into the lobes' colours.
			const Pins pins(_shaders, shader);
			const MxColor by = Read(pins, MXB_P_IN2, "a multiply's factor", cinema::Vector(1.0)) iferr_return;
			const MxColor carried = Times(carry, by) iferr_return;
			return Build(pins.Link(MXB_P_IN1), carried, depth + 1);
		}
		case MXB_TRANSLUCENT:
		case MXB_SUBSURFACE:
		case MXB_OREN_NAYAR:
		case MXB_SHEEN:
		case MXB_BURLEY:
		case MXB_SCHLICK:
		case MXB_DIELECTRIC:
		case MXB_CONDUCTOR: return Lobe(shader, type, carry);
		default: break;
	}
	const maxon::Char* const name = OctaneMaterialXNodeName(type);
	if (name)
		_shaders.NotTranslated(FormatString("the MaterialX node \"@\" in its BSDF graph is no BSDF node; it is left out.", maxon::String(name)));
	else
		_shaders.NotTranslated(FormatString("a \"@\" in its BSDF graph is no MaterialX BSDF node; it is left out.", shader->GetTypeName()));
	return NodeOutput();
}

// What a sheen takes of its base is one number for the surface.
void MxBuilder::NameSheenTexture()
{
	_shaders.NotTranslated("a texture in the colour, the roughness or the weight of a sheen BSDF over a base does not count for how much the sheen darkens the base; "
		"their values do."_s);
}

// layer(top, base): the top plus the base times what the top lets through (measured: a dielectric over red 0.808 = 0.042 + 0.958 x
// 0.8). Only a dielectric, a generalized Schlick or a sheen is a top: any other top renders alone, hiding the base (measured: blue
// over red renders blue), so the base is not built and nothing is said: it is Octane's own picture. A dielectric top in mode RT
// counts as R. An empty input is nothing.
//
// With the layer weight w, the top's Fresnel term F and what is carried c, the layer is c (w F tint + (1 - w F) base). The base was
// built with c already, so the mix's amount is w F alone, and c goes into the reflection's colour.
maxon::Result<NodeOutput> MxBuilder::Layer(cinema::BaseShader* shader, const MxColor& carry, maxon::Int depth)
{
	iferr_scope;
	const Pins pins(_shaders, shader);
	cinema::BaseShader* const top = pins.Link(MXB_P_TOP);
	cinema::BaseShader* const base = pins.Link(MXB_P_BASE);
	if (!top || !base)
		return Build(top ? top : base, carry, depth + 1);
	const NodeOutput collapsed = Collapse(shader, carry) iferr_return;
	if (collapsed.IsValid())
		return collapsed;
	const maxon::Int32 type = Pins::GenericType(top);
	if (type != MXB_DIELECTRIC && type != MXB_SCHLICK && type != MXB_SHEEN)
	{
		return Build(top, carry, depth + 1);
	}
	const NodeOutput below = Build(base, carry, depth + 1) iferr_return;
	const Pins lobe(_shaders, top);
	NodeGraph::LabelScope scope(_graph, top->GetName());
	if (type == MXB_SHEEN)
	{
		// The sheen added, the base times what the sheen keeps of it (without the factor a sheen layer is 0.045 to 0.094 too light).
		const NodeOutput sheen = Lobe(top, type, carry) iferr_return;
		const cinema::Vector color = lobe.VectorValue(MXB_P_COLOR, cinema::Vector(1.0));
		const maxon::Float64 keeps = SheenKeeps(lobe.Number(MXB_P_ROUGHNESS, 0.3), lobe.Number(MXB_P_WEIGHT, 1.0), (color.x + color.y + color.z) / 3.0);
		if (below.IsValid() && (lobe.Link(MXB_P_COLOR) || lobe.Link(MXB_P_ROUGHNESS) || lobe.Link(MXB_P_WEIGHT)))
			NameSheenTexture();
		PinInput kept;
		kept.value = cinema::Vector(keeps);
		NodeOutput under = below;
		if (keeps < 1.0 && below.IsValid())
		{
			under = MixShaders(_shaders, NodeOutput(), below, kept) iferr_return;
		}
		if (!under.IsValid())
			return sheen;
		const maxon::Int add = _graph.Add("ShaderNodeAddShader") iferr_return;
		_graph.Link(sheen, add, maxon::Int(0)) iferr_return;
		_graph.Link(under, add, 1) iferr_return;
		return NodeOutput { add, "Shader"_s };
	}
	NameLobe(lobe, type);
	++_lobes;
	const MxColor weight = Read(lobe, MXB_P_WEIGHT, "Layer weight", cinema::Vector(1.0)) iferr_return;
	const NodeOutput normal = Normal(lobe) iferr_return;
	const MxRoughness roughness = Alpha(lobe) iferr_return;
	NodeOutput fresnelTerm;
	MxColor share = weight;
	MxColor tint;
	if (type == MXB_SCHLICK)
	{
		// Mixed by Schlick's term times what the rough lobe keeps (Color0 0.04 over red: 0.0012, RMS 0.005; exponent 2: 0.0007).
		const MxColor energy = SchlickEnergy(roughness) iferr_return;
		share = Times(weight, energy) iferr_return;
		fresnelTerm = SchlickFactor(lobe, MxColor(), normal, tint) iferr_return;
	}
	else
	{
		// A dielectric over anything that did not collapse: mixed by the Fresnel node of its IOR times the weight, a Glossy BSDF of its
		// tint (over a diffuse, to compare: smooth 0.0004, RMS 0.008; alpha 0.3 RMS 0.031; over a conductor RMS 0.023).
		const MxColor ior = Read(lobe, MXB_P_IOR, "IOR", cinema::Vector(1.5)) iferr_return;
		tint = Read(lobe, MXB_P_TINT, "Tint", cinema::Vector(1.0)) iferr_return;
		const maxon::Int fresnel = _graph.Add("ShaderNodeFresnel") iferr_return;
		SetNumber(_shaders, fresnel, "IOR", Number(ior)) iferr_return;
		LinkNormal(fresnel, normal) iferr_return;
		fresnelTerm = NodeOutput { fresnel, "Fac"_s };
	}
	const MxColor color = Times(tint, carry) iferr_return;
	const NodeOutput glossy = Glossy(color, roughness, "MULTI_GGX", normal) iferr_return;
	PinInput amount;
	amount.value = cinema::Vector(0.5);
	amount.texture = Scaled(fresnelTerm, share) iferr_return;
	return MixShaders(_shaders, below, glossy, amount);
}

// mix(fg, bg, mix): fg x mix + bg x (1 - mix) (measured: 0.25 of red and blue (0.275, 0.100, 0.625)); an empty input is Octane's
// default grey of 0.7.
maxon::Result<NodeOutput> MxBuilder::Mix(cinema::BaseShader* shader, const MxColor& carry, maxon::Int depth)
{
	iferr_scope;
	const NodeOutput collapsed = Collapse(shader, carry) iferr_return;
	if (collapsed.IsValid())
		return collapsed;
	const Pins pins(_shaders, shader);
	NodeOutput parts[2];
	static const maxon::Int32 INPUTS[2] = { MXB_P_BG, MXB_P_FG };
	for (maxon::Int i = 0; i < 2; ++i)
	{
		if (cinema::BaseShader* const linked = pins.Link(INPUTS[i]))
		{
			parts[i] = Build(linked, carry, depth + 1) iferr_return;
		}
		else
		{
			parts[i] = Default(carry) iferr_return;
		}
	}
	const MxColor amount = Read(pins, MXB_P_MIX, "a mix's amount", cinema::Vector(0.5)) iferr_return;
	if (!parts[0].IsValid() && !parts[1].IsValid())
		return NodeOutput();
	return MixShaders(_shaders, parts[0], parts[1], Number(amount));
}

// add(in1, in2): the sum (measured: (0.3, 0.1, 0.1) + (0.1, 0.1, 0.4) renders (0.40, 0.20, 0.50)); an empty input is Octane's default
// grey of 0.7, as a mix's (measured: red (0.8, 0.1, 0.1) with the other input empty renders (1.0, 0.80, 0.80), clipped).
maxon::Result<NodeOutput> MxBuilder::Add(cinema::BaseShader* shader, const MxColor& carry, maxon::Int depth)
{
	iferr_scope;
	const Pins pins(_shaders, shader);
	NodeOutput parts[2];
	static const maxon::Int32 INPUTS[2] = { MXB_P_IN1, MXB_P_IN2 };
	for (maxon::Int i = 0; i < 2; ++i)
	{
		if (cinema::BaseShader* const linked = pins.Link(INPUTS[i]))
		{
			parts[i] = Build(linked, carry, depth + 1) iferr_return;
		}
		else
		{
			parts[i] = Default(carry) iferr_return;
		}
	}
	if (!parts[0].IsValid() || !parts[1].IsValid())
		return parts[0].IsValid() ? parts[0] : parts[1];
	const maxon::Int add = _graph.Add("ShaderNodeAddShader") iferr_return;
	_graph.Link(parts[0], add, maxon::Int(0)) iferr_return;
	_graph.Link(parts[1], add, 1) iferr_return;
	return NodeOutput { add, "Shader"_s };
}

//----------------------------------------------------------------------------------------
// The collapse onto one Principled BSDF
//----------------------------------------------------------------------------------------

// Reads the common stack from @p root down: layers whose top is a dielectric (the first of two the coat, the other the specular
// layer) or a sheen, and a mix with a generalized Schlick (the metal), down to an Oren-Nayar or Burley diffuse. False for any other
// graph. A metal must lie above the specular layer and below the coat.
maxon::Bool MxBuilder::ReadStack(cinema::BaseShader* root, MxStack& stack) const
{
	cinema::BaseShader* node = root;
	cinema::BaseShader* dielectrics[2] = { nullptr, nullptr };
	maxon::Int count = 0;
	maxon::Int metalAfter = -1;   // how many dielectric layers lie above the metal
	for (maxon::Int step = 0; step < 6 && node; ++step)
	{
		const maxon::Int32 type = Pins::GenericType(node);
		if (type == MXB_OREN_NAYAR || type == MXB_BURLEY)
		{
			stack.diffuse = node;
			break;
		}
		const Pins pins(_shaders, node);
		if (type == MXB_LAYER)
		{
			cinema::BaseShader* const top = pins.Link(MXB_P_TOP);
			const maxon::Int32 topType = Pins::GenericType(top);
			if (topType == MXB_DIELECTRIC && count < 2)
				dielectrics[count++] = top;
			else if (topType == MXB_SHEEN && !stack.sheen)
				stack.sheen = top;
			else
				return false;
			node = pins.Link(MXB_P_BASE);
		}
		else if (type == MXB_MIX && !stack.metal)
		{
			cinema::BaseShader* const fg = pins.Link(MXB_P_FG);
			cinema::BaseShader* const bg = pins.Link(MXB_P_BG);
			stack.metalIsForeground = Pins::GenericType(fg) == MXB_SCHLICK;
			if (!stack.metalIsForeground && Pins::GenericType(bg) != MXB_SCHLICK)
				return false;
			stack.metal = stack.metalIsForeground ? fg : bg;
			stack.mix = node;
			metalAfter = count;
			node = stack.metalIsForeground ? bg : fg;
		}
		else
		{
			return false;
		}
	}
	if (!stack.diffuse || count == 0)
		return false;
	stack.specular = dielectrics[count - 1];
	stack.coat = count == 2 ? dielectrics[0] : nullptr;
	if (stack.metal && metalAfter != (stack.coat ? 1 : 0))
		return false;
	return true;
}

// True when two pins give the same: the same shader linked into both, or neither linked and the same value.
maxon::Bool MxBuilder::SameInput(const Pins& a, maxon::Int32 pinA, const Pins& b, maxon::Int32 pinB, const cinema::Vector& fallback) const
{
	cinema::BaseShader* const linkA = a.Link(pinA);
	cinema::BaseShader* const linkB = b.Link(pinB);
	if (linkA || linkB)
		return linkA == linkB;
	const cinema::Vector difference = a.VectorValue(pinA, fallback) - b.VectorValue(pinB, fallback);
	return maxon::Abs(difference.x) < 1e-4 && maxon::Abs(difference.y) < 1e-4 && maxon::Abs(difference.z) < 1e-4;
}

// True when two lobes have the same normal: the same shader or none in both Normal pins and in both Bump pins, a bump of one height.
maxon::Bool MxBuilder::SameNormal(const Pins& a, const Pins& b)
{
	if (a.Link(MXB_P_NORMAL) != b.Link(MXB_P_NORMAL) || a.Link(MXB_P_BUMP) != b.Link(MXB_P_BUMP))
		return false;
	return !a.Link(MXB_P_BUMP) || maxon::Abs(a.Number(MXB_P_BUMP_HEIGHT, 0.001) - b.Number(MXB_P_BUMP_HEIGHT, 0.001)) < 1e-9;
}

// True when the stack's values fit one Principled BSDF: what is carried is a plain grey, the weights are plain numbers, the
// specular layer reflects (mode R, or RT which counts as R on a top), every lobe but the coat has one normal (the Principled BSDF
// has one Normal, and a Coat Normal), and a metal has the diffuse's own colour, the specular layer's roughness, a white Color82 and
// Color90, the exponent 5 and the weight 1, mixed in by a plain number.
maxon::Bool MxBuilder::Collapses(const MxStack& stack, const MxColor& carry)
{
	if (!carry.IsGrey())
		return false;
	const Pins diffuse(_shaders, stack.diffuse);
	const Pins specular(_shaders, stack.specular);
	if (diffuse.Link(MXB_P_WEIGHT) || specular.Link(MXB_P_WEIGHT) || specular.Text(MXB_P_SCATTER_MODE, "R"_s) == "T"_s)
		return false;
	if (!SameNormal(diffuse, specular))
		return false;
	if (stack.coat)
	{
		const Pins coat(_shaders, stack.coat);
		if (coat.Text(MXB_P_SCATTER_MODE, "R"_s) == "T"_s)
			return false;
	}
	if (stack.sheen)
	{
		const Pins sheen(_shaders, stack.sheen);
		if (sheen.Link(MXB_P_WEIGHT) || sheen.Link(MXB_P_ROUGHNESS) || !SameNormal(sheen, specular))
			return false;
	}
	if (!stack.metal)
		return true;
	const Pins metal(_shaders, stack.metal);
	const Pins mix(_shaders, stack.mix);
	if (!SameNormal(metal, specular))
		return false;
	const maxon::Bool rough = Pins::GenericType(stack.diffuse) == MXB_OREN_NAYAR && !diffuse.Switch(MXB_P_ENERGY_COMPENSATION, false) &&
		(diffuse.Number(MXB_P_ROUGHNESS, 0.0) > 0.0 || diffuse.Link(MXB_P_ROUGHNESS));
	return metal.Text(MXB_P_SCATTER_MODE, "R"_s) == "R"_s && !metal.Link(MXB_P_WEIGHT) && metal.Number(MXB_P_WEIGHT, 1.0) == 1.0 &&
		!metal.Link(MXB_P_COLOR90) && metal.VectorValue(MXB_P_COLOR90, cinema::Vector(1.0)) == cinema::Vector(1.0) &&
		!metal.Link(MXB_P_COLOR82) && metal.VectorValue(MXB_P_COLOR82, cinema::Vector(1.0)) == cinema::Vector(1.0) &&
		!metal.Link(MXB_P_EXPONENT) && maxon::Abs(metal.Number(MXB_P_EXPONENT, 5.0) - 5.0) < 1e-6 &&
		SameInput(metal, MXB_P_COLOR0, diffuse, MXB_P_COLOR, cinema::Vector(1.0)) && diffuse.Number(MXB_P_WEIGHT, 1.0) == 1.0 && !rough && !stack.sheen &&
		SameInput(metal, MXB_P_ROUGHNESS, specular, MXB_P_ROUGHNESS, cinema::Vector(0.05, 0.05, 0.0)) && (stack.metalIsForeground || !mix.Link(MXB_P_MIX));
}

// What the base colour of a stack with a metal is multiplied by for the light a rough generalized Schlick loses (SchlickEnergy): the
// Base Color is the diffuse's and the metal's, so it is 1 - metallic x (1 - energy), exact for no metal and for all metal.
maxon::Result<MxColor> MxBuilder::MetalKeeps(const MxColor& metallic, const MxRoughness& roughness)
{
	iferr_scope;
	const MxColor energy = SchlickEnergy(roughness) iferr_return;
	if (energy.Is(1.0))
		return energy;
	const maxon::Float64 amount = maxon::Clamp01(metallic.Mean());
	MxColor keeps = MxColor::Of(1.0 - amount * (1.0 - energy.value.x));
	if (!metallic.IsTextured() && !energy.IsTextured())
		return keeps;
	const maxon::Int node = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(node, "operation", "MULTIPLY_ADD"_s);
	_graph.SetInput(node, "Value", amount);
	_graph.SetInput(node, "Value_001", energy.value.x - 1.0);
	_graph.SetInput(node, "Value_002", 1.0);
	if (metallic.IsTextured())
	{
		_graph.Link(metallic.out, node, "Value") iferr_return;
	}
	if (energy.IsTextured())
	{
		const NodeOutput lost = _shaders.Math("SUBTRACT", energy.out, 1.0) iferr_return;
		_graph.Link(lost, node, "Value_001") iferr_return;
	}
	keeps.out = NodeOutput { node, "Value"_s };
	return keeps;
}

// The common stack as one Principled BSDF (the better match for a rough dielectric over a diffuse, RMS 0.007 against the tree's
// 0.031; what Eevee shades well; what a user wants to see after "Convert to Cycles Material"): the diffuse the Base Color (a
// compensated Oren-Nayar's roughness the Diffuse Roughness), the dielectric the IOR, Roughness, Specular Tint and Specular IOR Level
// (0.5 x its weight), a second dielectric above the Coat, a sheen layer the Sheen (the base colour times what the sheen keeps), a
// metal mixed in the Metallic. Invalid, with nothing written, for any other graph. Measured: IOR 1.5 0.0003, RMS 0.004; alpha 0.3
// 0.004, RMS 0.007; a coat over a rough dielectric over red 0.002, RMS 0.006; with a metal mixed in at 0.5 0.022, RMS 0.0075.
maxon::Result<NodeOutput> MxBuilder::Collapse(cinema::BaseShader* root, const MxColor& carry)
{
	iferr_scope;
	MxStack stack;
	if (!ReadStack(root, stack) || !Collapses(stack, carry))
		return NodeOutput();
	const Pins diffuse(_shaders, stack.diffuse);
	const Pins specular(_shaders, stack.specular);
	NameLobe(diffuse, Pins::GenericType(stack.diffuse));
	NameLobe(specular, MXB_DIELECTRIC);
	_lobes += 2;
	const maxon::Float64 grey = carry.value.x;
	const maxon::Int node = _graph.Add("ShaderNodeBsdfPrincipled") iferr_return;

	// --- the diffuse
	maxon::Float64 baseScale = grey * diffuse.Number(MXB_P_WEIGHT, 1.0);
	if (Pins::GenericType(stack.diffuse) == MXB_OREN_NAYAR)
	{
		const MxColor roughness = Read(diffuse, MXB_P_ROUGHNESS, "Roughness", cinema::Vector(0.0)) iferr_return;
		if (diffuse.Switch(MXB_P_ENERGY_COMPENSATION, false))
		{
			SetNumber(_shaders, node, "Diffuse Roughness", Number(roughness)) iferr_return;
		}
		else
		{
			if (roughness.IsTextured())
				_shaders.NotTranslated("a texture in the roughness of an Oren-Nayar BSDF without energy compensation is not translated; its value darkens the colour."_s);
			baseScale *= PlainOrenNayar(maxon::Clamp01(roughness.Mean()));
		}
	}
	// --- the sheen
	if (stack.sheen)
	{
		const Pins sheen(_shaders, stack.sheen);
		NameLobe(sheen, MXB_SHEEN);
		const maxon::Float64 weight = sheen.Number(MXB_P_WEIGHT, 1.0);
		const maxon::Float64 roughness = sheen.Number(MXB_P_ROUGHNESS, 0.3);
		const MxColor color = Read(sheen, MXB_P_COLOR, "Color", cinema::Vector(1.0)) iferr_return;
		if (color.IsTextured())
			NameSheenTexture();
		baseScale *= SheenKeeps(roughness, weight, color.Mean());
		_graph.SetInput(node, "Sheen Weight", maxon::Clamp01(weight * grey));
		_graph.SetInput(node, "Sheen Roughness", maxon::Clamp01(roughness));
		const PinInput tint = Rendered(color) iferr_return;
		SetColor(_graph, node, "Sheen Tint", tint) iferr_return;
	}

	// --- the dielectric
	const MxColor ior = Read(specular, MXB_P_IOR, "IOR", cinema::Vector(1.5)) iferr_return;
	SetNumber(_shaders, node, "IOR", Number(ior)) iferr_return;
	const MxRoughness roughness = Alpha(specular) iferr_return;
	SetRoughness(node, roughness, SOCKETS_PRINCIPLED) iferr_return;
	_graph.SetInput(node, "Specular IOR Level", 0.5 * maxon::Clamp01(specular.Number(MXB_P_WEIGHT, 1.0) * grey));
	const MxColor tint = Read(specular, MXB_P_TINT, "Tint", cinema::Vector(1.0)) iferr_return;
	const PinInput specularTint = Rendered(tint) iferr_return;
	SetColor(_graph, node, "Specular Tint", specularTint) iferr_return;
	const NodeOutput normal = Normal(specular) iferr_return;   // every lobe's but the coat's (Collapses)
	LinkNormal(node, normal) iferr_return;

	// --- the metal
	MxColor baseFactor = MxColor::Of(baseScale);
	if (stack.metal)
	{
		const Pins metal(_shaders, stack.metal);
		const Pins mix(_shaders, stack.mix);
		NameLobe(metal, MXB_SCHLICK);
		MxColor amount = Read(mix, MXB_P_MIX, "a mix's amount", cinema::Vector(0.5)) iferr_return;
		if (!stack.metalIsForeground)
			amount.value = cinema::Vector(1.0) - amount.value;
		SetNumber(_shaders, node, "Metallic", Number(amount)) iferr_return;
		const MxColor keeps = MetalKeeps(amount, roughness) iferr_return;
		baseFactor = Times(baseFactor, keeps) iferr_return;
	}
	const MxColor base = Read(diffuse, MXB_P_COLOR, "Color", cinema::Vector(0.18)) iferr_return;
	ColorTimes(node, "Base Color", base, baseFactor) iferr_return;
	// --- the coat
	if (stack.coat)
	{
		const Pins coat(_shaders, stack.coat);
		NameLobe(coat, MXB_DIELECTRIC);
		const MxColor weight = Read(coat, MXB_P_WEIGHT, "Layer weight", cinema::Vector(1.0)) iferr_return;
		SetNumber(_shaders, node, "Coat Weight", Number(weight), grey) iferr_return;
		const MxColor coatIor = Read(coat, MXB_P_IOR, "IOR", cinema::Vector(1.5)) iferr_return;
		SetNumber(_shaders, node, "Coat IOR", Number(coatIor)) iferr_return;
		const MxRoughness coatRoughness = Alpha(coat) iferr_return;
		if (coatRoughness.IsAnisotropic())
			_shaders.NotTranslated("the anisotropy of a dielectric BSDF that becomes the Coat is not translated (Blender's Coat has none); it is equally rough in both "
				"directions."_s);
		SetNumber(_shaders, node, "Coat Roughness", coatRoughness.roughness) iferr_return;
		const MxColor coatTint = Read(coat, MXB_P_TINT, "Tint", cinema::Vector(1.0)) iferr_return;
		const PinInput coatColor = Rendered(coatTint) iferr_return;
		SetColor(_graph, node, "Coat Tint", coatColor) iferr_return;
		const NodeOutput coatNormal = Normal(coat) iferr_return;
		LinkNormal(node, coatNormal, "Coat Normal") iferr_return;
	}
	return NodeOutput { node, "BSDF"_s };
}

//----------------------------------------------------------------------------------------
// The look-alike of a graph that cannot be followed
//----------------------------------------------------------------------------------------

// The first diffuse and the first reflecting lobe anywhere below @p shader (through every link of every node, each node once: @p seen).
void MxBuilder::Find(cinema::BaseShader* shader, maxon::Int depth, maxon::BaseArray<cinema::BaseShader*>& seen, cinema::BaseShader*& diffuse,
	cinema::BaseShader*& reflecting) const
{
	if (!shader || depth > MX_DEPTH || (diffuse && reflecting))
		return;
	for (const cinema::BaseShader* const before : seen)
	{
		if (before == shader)
			return;
	}
	iferr (seen.Append(shader))
		return;
	const maxon::Int32 type = Pins::GenericType(shader);
	if (!diffuse && (type == MXB_OREN_NAYAR || type == MXB_BURLEY))
		diffuse = shader;
	if (!reflecting && (type == MXB_DIELECTRIC || type == MXB_SCHLICK || type == MXB_CONDUCTOR))
		reflecting = shader;
	const cinema::BaseContainer* const links = shader->GetDataInstanceRef().GetContainerInstance(OCTANE_NODE_PIN_LINKS);
	if (!links)
		return;
	const cinema::BaseDocument* const doc = _shaders.GetExporter().GetDocument();
	for (maxon::Int32 i = 0; i < 4096; ++i)
	{
		const maxon::Int32 id = links->GetIndexId(i);
		if (id == NOTOK)
			break;
		cinema::BaseList2D* const linked = const_cast<cinema::BaseList2D*>(links->GetLink(id, doc));
		if (linked && linked->IsInstanceOf(Xbase))
			Find(static_cast<cinema::BaseShader*>(linked), depth + 1, seen, diffuse, reflecting);
	}
}

// A graph that gave nothing (its root is no MaterialX BSDF node, or every lobe was left out): a Principled BSDF of the first
// diffuse's colour found in the graph and the first reflecting lobe's roughness, named so; with neither, a plain grey.
maxon::Result<NodeOutput> MxBuilder::LookAlike(cinema::BaseShader* root)
{
	iferr_scope;
	cinema::BaseShader* diffuse = nullptr;
	cinema::BaseShader* reflecting = nullptr;
	maxon::BaseArray<cinema::BaseShader*> seen;
	Find(root, 0, seen, diffuse, reflecting);
	const maxon::Int node = _graph.Add("ShaderNodeBsdfPrincipled") iferr_return;
	_graph.SetInput(node, "Base Color", cinema::Vector(0.5));
	_graph.SetInput(node, "Roughness", 0.5);
	if (!diffuse && !reflecting)
	{
		_shaders.NotTranslated("its MaterialX BSDF graph cannot be followed; it renders in a plain grey."_s);
		return NodeOutput { node, "BSDF"_s };
	}
	_shaders.NotTranslated("its MaterialX BSDF graph cannot be followed; it renders as a look-alike of the first diffuse colour and the first roughness found in it."_s);
	if (diffuse)
	{
		const Pins pins(_shaders, diffuse);
		const MxColor color = Read(pins, MXB_P_COLOR, "Color", cinema::Vector(0.18)) iferr_return;
		ColorTimes(node, "Base Color", color, MxColor()) iferr_return;
	}
	if (reflecting)
	{
		const Pins pins(_shaders, reflecting);
		const MxRoughness roughness = Alpha(pins) iferr_return;
		SetNumber(_shaders, node, "Roughness", roughness.roughness) iferr_return;
	}
	return NodeOutput { node, "BSDF"_s };
}

//----------------------------------------------------------------------------------------
// The surface
//----------------------------------------------------------------------------------------

maxon::Result<NodeOutput> MxBuilder::Surface()
{
	iferr_scope;
	const Pins pins(_shaders, _material);
	_roundEdges = pins.Link(MX_SURFACE_ROUND_EDGES);

	// --- what is named: the switches off their defaults, an emission shader (measured: it renders nothing)
	if (pins.Switch(MX_SURFACE_THIN_WALL, false))
		_shaders.NotTranslated("\"Thin wall\" is not translated; it refracts as a solid."_s);
	if (pins.Switch(MX_SURFACE_FAKE_SHADOWS, false))
		_shaders.NotTranslated("\"Fake shadows\" is not translated."_s);
	if (!pins.Switch(MX_SURFACE_SMOOTH, true))
		_shaders.NotTranslated("\"Smooth\" off (flat shading) is not translated; the mesh's own shading is used."_s);
	if (pins.Integer(MX_SURFACE_PRIORITY, 0) != 0)
		_shaders.NotTranslated("its dielectric priority is not translated."_s);
	pins.NameLink(MX_SURFACE_EMISSION, "an emission shader in its \"Emission\" pin is not translated (Octane renders none from it either); its EDF is."_s);
	OctaneDisplacementOf(_shaders, _material, pins.Link(MX_SURFACE_DISPLACEMENT)) iferr_return;

	// --- the BSDF graph; an empty pin is Octane's default grey of 0.7 (measured 0.700)
	NodeOutput surface;
	cinema::BaseShader* const root = pins.Link(MX_BSDF);
	if (!root)
	{
		surface = OctaneDefaultSurface(_shaders) iferr_return;
	}
	else
	{
		surface = Build(root, MxColor(), 0) iferr_return;
		if (_lobes == 0)
		{
			surface = LookAlike(root) iferr_return;
		}
	}

	// --- the EDF: its colour is the radiance seen, added to the surface (measured: (0.5, 0.25, 0.1) over black renders that; (0.2,
	// 0.1, 0.05) over a grey of 0.5 (0.70, 0.60, 0.55)); from the front only, as OpenPBR's emission.
	const MxColor edf = Read(pins, MX_EDF, "EDF", cinema::Vector(0.0)) iferr_return;
	if (edf.IsTextured() || edf.value != cinema::Vector(0.0))
	{
		const maxon::Int emission = _graph.Add("ShaderNodeEmission") iferr_return;
		const PinInput color = Rendered(edf) iferr_return;
		SetColor(_graph, emission, "Color", color) iferr_return;
		const NodeOutput front = FrontOnly(_graph) iferr_return;
		_graph.SetInput(emission, "Strength", 1.0);
		_graph.Link(front, emission, "Strength") iferr_return;
		if (surface.IsValid())
		{
			const maxon::Int add = _graph.Add("ShaderNodeAddShader") iferr_return;
			_graph.Link(surface, add, maxon::Int(0)) iferr_return;
			_graph.Link(NodeOutput { emission, "Emission"_s }, add, 1) iferr_return;
			surface = NodeOutput { add, "Shader"_s };
		}
		else
		{
			surface = NodeOutput { emission, "Emission"_s };
		}
	}
	if (!surface.IsValid())
	{
		// Nothing at all (a layer or an add without inputs): black.
		const maxon::Int black = _graph.Add("ShaderNodeBsdfDiffuse") iferr_return;
		_graph.SetInput(black, "Color", cinema::Vector(0.0));
		surface = NodeOutput { black, "BSDF"_s };
	}

	// --- opacity: what is not opaque is transparent (measured: 0.5 lets half of what is behind through)
	const MxColor opacity = Read(pins, MX_SURFACE_OPACITY, "Opacity", cinema::Vector(1.0)) iferr_return;
	if (opacity.IsTextured() || opacity.Mean() < 1.0)
	{
		const maxon::Int transparent = _graph.Add("ShaderNodeBsdfTransparent") iferr_return;
		_graph.SetInput(transparent, "Color", cinema::Vector(1.0));
		surface = MixShaders(_shaders, NodeOutput { transparent, "BSDF"_s }, surface, Number(opacity)) iferr_return;
	}
	return surface;
}

} // namespace

maxon::Result<NodeOutput> BuildOctaneMaterialX(OctaneShaders& shaders, cinema::BaseMaterial* material)
{
	MxBuilder builder(shaders, material);
	return builder.Surface();
}

} // namespace cyclesrender
