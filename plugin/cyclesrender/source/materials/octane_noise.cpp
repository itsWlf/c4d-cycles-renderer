// SPDX-License-Identifier: Apache-2.0
// Octane's procedural textures (octane_nodes.h): Noise (its types Perlin, Turbulence, Circular, Chips, Voronoi), Turbulence, Marble,
// Ridged fractal, the Cinema 4D noise node and the Sine, Triangle and Saw waves. Measured against Octane's render (0.4.0, O2 step 5;
// docs/reference/c4d-sdk.md, "Octane", "Procedural textures"; the probes are internal/o2n/probe_space.py, probe_params.py and
// probe_cheap.py, Blender's side fitted with internal/o2n/fit_blender.py). The noises are look-alikes: Blender's textures with Octane's
// mean, spread and feature size, not Octane's pattern; the waves are exact.

#include "c4d.h"

#include "../scene/octane_ids.h"
#include "../scene/parameters.h"
#include "material_export.h"
#include "noise_lookalike.h"
#include "octane_nodes.h"

namespace cyclesrender
{

// Measured (internal/o2n/probe_space.py): Octane's noises lie on the UV map (the texture tag's tiles of 2 halve their features, a plane
// of half the size shows the same pattern half as large, the object's scale, its place and the document's unit change nothing). Its
// Perlin noise has the statistics of Blender's Noise Texture at 10 per unit of the UV map (one octave: spread 0.123 against Blender's
// 0.1276, the distance at which the picture is half as alike 0.0383 against 0.039 of a unit), its octaves Blender's fBM with a
// lacunarity of 2, normalised, omega its roughness (5 octaves at omega 0.25, 0.5, 0.75: spreads 0.095, 0.073, 0.059 against 0.099,
// 0.076, 0.061). Octane's values are Blender's moved towards 0.5 by 0.964; its features 4.5 % finer than Blender's at 10 (compared
// through the plugin: the half-alike distance 0.0307 against 0.0321 of a unit), so 10.45. The marble's sine is 10 radians a unit.
static const maxon::Float64 PERLIN_FREQUENCY = 10.45;
static const maxon::Float64 PERLIN_AMPLITUDE = 0.964;
// The cell kinds' frequencies, fitted to the feature size (Voronoi 0.0438 of a unit, Circular 0.0388, Chips 0.0262) and corrected once
// through the plugin: Blender's Voronoi colour, F1 distance and distance to the edge at these frequencies.
static const maxon::Float64 VORONOI_FREQUENCY = 8.3, CIRCULAR_FREQUENCY = 9.5, CHIPS_FREQUENCY = 8.5;
static const maxon::Float64 MARBLE_FREQUENCY = 10.0;
// How far the marble's turbulence moves its bands' phase per unit of variance (radians per unit of turbulence), fitted.
static const maxon::Float64 MARBLE_TURBULENCE = 10.0;
// Manual octave sums stop here (an octave of omega 0.5 to the 8th weighs 0.4 %).
static const maxon::Int MAX_OCTAVES = 8;

// Octane's Noise contrast as the S-curve of SCurve: k at contrast c, fitted to the transfer of every pixel of a noise (probe_params.py,
// contrast 0.1: unchanged, 0.5: 0.485, 2: 1.66, 10: 5.5; the contrast of 0.01 by default changes nothing). A look-alike: at contrast 10
// Octane's curve is softer at its ends than one k gives (within 0.02).
static maxon::Float64 NoiseContrastK(maxon::Float64 contrast)
{
	static const maxon::Float64 TABLE[][2] = { { 0.1, 0.0 }, { 0.5, 0.485 }, { 2.0, 1.66 }, { 10.0, 5.5 } };
	const maxon::Int count = sizeof(TABLE) / sizeof(TABLE[0]);
	if (contrast <= TABLE[0][0])
		return 0.0;
	if (contrast >= TABLE[count - 1][0])
		return TABLE[count - 1][1] * maxon::Sqrt(contrast / TABLE[count - 1][0]);
	for (maxon::Int i = 1; i < count; ++i)
	{
		if (contrast <= TABLE[i][0])
		{
			const maxon::Float64 f = (contrast - TABLE[i - 1][0]) / (TABLE[i][0] - TABLE[i - 1][0]);
			return TABLE[i - 1][1] + (TABLE[i][1] - TABLE[i - 1][1]) * f;
		}
	}
	return TABLE[count - 1][1];
}

//----------------------------------------------------------------------------------------
// Where a procedural texture reads
//----------------------------------------------------------------------------------------

maxon::Result<NodeOutput> OctaneShaders::ProceduralUv(cinema::BaseShader* shader, maxon::Int32 transformId, maxon::Int32 projectionId, const Walk& walk)
{
	iferr_scope;
	// As Checks: the texture tag's placement and the texture's Projection, then the UVW Transforms above and its own Transform about the
	// UV origin (a noise has no middle).
	Walk plain = walk;
	plain.uvwCount = 0;
	maxon::Bool box = false;
	maxon::Bool clip = false;
	NodeOutput uv = Placement(shader, NOTOK, projectionId, plain, box, clip) iferr_return;
	if (box)
		NotTranslated(FormatString("a procedural texture in @ on a box projection is not translated; it lies on the UV map.", maxon::String(walk.channel)));
	if (!uv.IsValid() || box)
	{
		const maxon::Int coordinates = _graph.Add("ShaderNodeTexCoord") iferr_return;
		uv = NodeOutput { coordinates, "UV"_s };
	}
	for (maxon::Int i = 0; i < walk.uvwCount; ++i)
	{
		uv = ApplyTransform(uv, walk.uvwTransforms[i], walk, 0.0) iferr_return;
	}
	if (transformId != NOTOK)
	{
		uv = ApplyTransform(uv, GetShaderParameter(shader, transformId, _exporter.GetDocument()), walk, 0.0) iferr_return;
	}
	return uv;
}

// @p uv times @p frequency plus @p offset: the place in the noise's own units.
static maxon::Result<NodeOutput> Scaled(NodeGraph& graph, const NodeOutput& uv, const cinema::Vector& frequency, const cinema::Vector& offset)
{
	iferr_scope;
	const maxon::Int node = graph.Add("ShaderNodeVectorMath") iferr_return;
	graph.SetProperty(node, "operation", "MULTIPLY_ADD"_s);
	graph.Link(uv, node, "Vector") iferr_return;
	graph.SetInput(node, "Vector_001", frequency);
	graph.SetInput(node, "Vector_002", offset);
	return NodeOutput { node, "Vector"_s };
}

// Blender's one-octave or fractal Noise Texture at @p at: its Fac.
static maxon::Result<NodeOutput> PerlinNoise(NodeGraph& graph, const NodeOutput& at, maxon::Float64 detail, maxon::Float64 roughness)
{
	iferr_scope;
	const maxon::Int noise = graph.Add("ShaderNodeTexNoise") iferr_return;
	graph.SetProperty(noise, "noise_dimensions", "3D"_s);
	graph.SetProperty(noise, "normalize", true);
	graph.SetInput(noise, "Scale", 1.0);
	graph.SetInput(noise, "Detail", detail);
	graph.SetInput(noise, "Roughness", roughness);
	graph.SetInput(noise, "Lacunarity", 2.0);
	graph.SetInput(noise, "Distortion", 0.0);
	graph.Link(at, noise, "Vector") iferr_return;
	return NodeOutput { noise, "Fac"_s };
}

maxon::Result<OctaneValue> OctaneShaders::Octave(maxon::Int32 kind, const NodeOutput& at)
{
	iferr_scope;
	if (kind == NOISE_TYPE_TURBULENCE)
	{
		// Measured on every pixel of one octave against Octane's Perlin noise of the same place (probe_params.py): t = 4.2 n^2 / (1 + 2.2 n^2),
		// n = 2 (perlin - 0.5) (within 0.005).
		const NodeOutput fac = PerlinNoise(_graph, at, 0.0, 0.5) iferr_return;
		const OctaneValue n = ScalarMath("MULTIPLY_ADD", OctaneValue::Of(fac), OctaneValue::Of(2.0 * PERLIN_AMPLITUDE), OctaneValue::Of(-PERLIN_AMPLITUDE)) iferr_return;
		const OctaneValue square = ScalarMath("MULTIPLY", n, n) iferr_return;
		const OctaneValue top = ScalarMath("MULTIPLY", square, OctaneValue::Of(4.2)) iferr_return;
		const OctaneValue bottom = ScalarMath("MULTIPLY_ADD", square, OctaneValue::Of(2.2), OctaneValue::Of(1.0)) iferr_return;
		return ScalarMath("DIVIDE", top, bottom);
	}
	// Circular: bright round cells, darker towards their edges: 1.231 - 1.86 F1 held to 0..1 (one octave: mean 0.674, spread 0.188 in
	// Octane). Chips: dark lines between cells, 2.07 x the distance to the edge - 0.024 (0.234 and 0.195).
	const maxon::Bool chips = kind == NOISE_TYPE_CHIPS;
	const maxon::Int voronoi = _graph.Add("ShaderNodeTexVoronoi") iferr_return;
	_graph.SetProperty(voronoi, "voronoi_dimensions", "3D"_s);
	_graph.SetProperty(voronoi, "feature", chips ? "DISTANCE_TO_EDGE"_s : "F1"_s);
	_graph.SetProperty(voronoi, "normalize", true);
	_graph.SetInput(voronoi, "Scale", 1.0);
	_graph.SetInput(voronoi, "Randomness", 1.0);
	_graph.Link(at, voronoi, "Vector") iferr_return;
	const OctaneValue distance = OctaneValue::Of(NodeOutput { voronoi, "Distance"_s });
	if (chips)
		return ScalarMath("MULTIPLY_ADD", distance, OctaneValue::Of(2.07), OctaneValue::Of(-0.024));
	const OctaneValue raised = ScalarMath("MULTIPLY_ADD", distance, OctaneValue::Of(-1.86), OctaneValue::Of(1.231)) iferr_return;
	return ScalarMath("MINIMUM", raised, OctaneValue::Of(1.0));
}

maxon::Result<OctaneValue> OctaneShaders::OctaveSum(maxon::Int32 kind, const NodeOutput& at, maxon::Int octaves, maxon::Float64 omega)
{
	iferr_scope;
	// Octane's octaves are a sum weighted by omega^i at twice the frequency each, divided by the weights' sum (measured: one octave of
	// turbulence spreads 0.208, two 0.155, three 0.137, as computed for independent octaves; the mean stays 0.195).
	const maxon::Int count = maxon::ClampValue(octaves, maxon::Int(1), MAX_OCTAVES);
	OctaneValue sum;
	maxon::Float64 weight = 1.0;
	maxon::Float64 total = 0.0;
	for (maxon::Int i = 0; i < count; ++i)
	{
		NodeOutput place = at;
		if (i > 0)
		{
			const maxon::Float64 f = maxon::Pow(2.0, maxon::Float64(i));
			place = Scaled(_graph, at, cinema::Vector(f), cinema::Vector(13.1 * maxon::Float64(i), 7.3 * maxon::Float64(i), 3.7 * maxon::Float64(i))) iferr_return;
		}
		const OctaneValue octave = Octave(kind, place) iferr_return;
		if (i == 0)
		{
			sum = octave;
		}
		else
		{
			const OctaneValue weighted = ScalarMath("MULTIPLY", octave, OctaneValue::Of(weight)) iferr_return;
			sum = ScalarMath("ADD", sum, weighted) iferr_return;
		}
		total += weight;
		weight *= omega;
	}
	if (total == 1.0)
		return sum;
	return ScalarMath("MULTIPLY", sum, OctaneValue::Of(1.0 / total));
}

maxon::Result<OctaneValue> OctaneShaders::NoiseOutput(const OctaneValue& value, maxon::Float64 contrast, maxon::Float64 gamma, maxon::Bool invert,
	const OctaneValue& power)
{
	iferr_scope;
	// Measured on every pixel against the noise without the setting: the contrast an S-curve about 0.5, the gamma x^gamma (2: the mean
	// 0.253 = E[x^2] of 0.498 and 0.073), invert 1 - x, the power a factor (0.5 halves the mean and the spread).
	OctaneValue result = value;
	const maxon::Float64 k = NoiseContrastK(contrast);
	if (k > 1e-6)
	{
		result = SCurve(result, k) iferr_return;
	}
	if (gamma != 1.0 && gamma > 0.0)
	{
		const OctaneValue floor = ScalarMath("MAXIMUM", result, OctaneValue::Of(0.0)) iferr_return;
		result = ScalarMath("POWER", floor, OctaneValue::Of(gamma)) iferr_return;
	}
	if (invert)
	{
		result = ScalarMath("SUBTRACT", OctaneValue::Of(1.0), result) iferr_return;
	}
	if (!power.IsConstant() || power.value != cinema::Vector(1.0))
	{
		if (power.IsConstant())
		{
			result = ScalarMath("MULTIPLY", result, OctaneValue::Of(power.value.x)) iferr_return;
		}
		else
		{
			result = VectorMath("MULTIPLY", result, power) iferr_return;
		}
	}
	return result;
}

// A setting with a link beside it that the look-alike takes as a number: the float, and a line when something is linked.
static maxon::Float64 Plain(OctaneShaders& shaders, cinema::BaseShader* shader, maxon::Int32 valueId, maxon::Int32 linkId, maxon::Float64 fallback,
	const maxon::Char* what, const maxon::Char* channel)
{
	if (GetShaderParameter(shader, linkId, shaders.GetExporter().GetDocument()))
	{
		shaders.NotTranslated(FormatString("a texture linked into the @ of a \"@\" node in @ is not translated; its value is used.", maxon::String(what),
			shader->GetTypeName(), maxon::String(channel)));
	}
	return GetFloatParameter(shader, valueId, fallback);
}

//----------------------------------------------------------------------------------------
// The kinds
//----------------------------------------------------------------------------------------

maxon::Result<OctaneValue> OctaneShaders::NoiseTexture(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	const maxon::Int32 type = GetIntParameter(shader, NOISE_TYPE, NOISE_TYPE_PERLIN);
	NotTranslated(FormatString("the Octane node \"@\" in @ is translated as a look-alike: Blender's texture with Octane's mean, spread and feature size, not "
		"Octane's pattern.", shader->GetTypeName(), maxon::String(walk.channel)));
	const maxon::Int octaves = maxon::ClampValue(maxon::Int(GetIntParameter(shader, NOISE_OCTAVES, 5)), maxon::Int(1), maxon::Int(16));
	const maxon::Float64 omega = maxon::ClampValue(Plain(*this, shader, NOISE_OMEGA, NOISE_OMEGA_LINK, 0.5, "omega", walk.channel), 0.0, 1.0);
	const NodeOutput uv = ProceduralUv(shader, NOISE_TRANSFORM_LINK, NOISE_PROJECTION_LINK, walk) iferr_return;
	OctaneValue value;
	switch (type)
	{
		case NOISE_TYPE_TURBULENCE:
		case NOISE_TYPE_CIRCULAR:
		case NOISE_TYPE_CHIPS:
		{
			const maxon::Float64 f = type == NOISE_TYPE_TURBULENCE ? PERLIN_FREQUENCY : (type == NOISE_TYPE_CHIPS ? CHIPS_FREQUENCY : CIRCULAR_FREQUENCY);
			const NodeOutput at = Scaled(_graph, uv, cinema::Vector(f), cinema::Vector(0.0)) iferr_return;
			value = OctaveSum(type, at, octaves, omega) iferr_return;
			break;
		}
		case NOISE_TYPE_VORONOI:
		{
			// Flat cells of a random grey, uniform (one octave: mean 0.49, spread 0.29 in Octane), the octaves summed as Blender's fractal
			// Voronoi sums its colours.
			const NodeOutput at = Scaled(_graph, uv, cinema::Vector(VORONOI_FREQUENCY), cinema::Vector(0.0)) iferr_return;
			const maxon::Int voronoi = _graph.Add("ShaderNodeTexVoronoi") iferr_return;
			_graph.SetProperty(voronoi, "voronoi_dimensions", "3D"_s);
			_graph.SetProperty(voronoi, "feature", "F1"_s);
			_graph.SetProperty(voronoi, "normalize", true);
			_graph.SetInput(voronoi, "Scale", 1.0);
			_graph.SetInput(voronoi, "Randomness", 1.0);
			_graph.SetInput(voronoi, "Detail", maxon::Float64(octaves - 1));
			_graph.SetInput(voronoi, "Roughness", omega);
			_graph.SetInput(voronoi, "Lacunarity", 2.0);
			_graph.Link(at, voronoi, "Vector") iferr_return;
			value = Component(OctaneValue::Of(NodeOutput { voronoi, "Color"_s }), 0) iferr_return;
			break;
		}
		default:
		{
			if (type != NOISE_TYPE_PERLIN)
				NotTranslated(FormatString("a Noise texture in @ has a type (@) that is not translated; Perlin is used.", maxon::String(walk.channel), type));
			const NodeOutput at = Scaled(_graph, uv, cinema::Vector(PERLIN_FREQUENCY), cinema::Vector(0.0)) iferr_return;
			const NodeOutput fac = PerlinNoise(_graph, at, maxon::Float64(octaves - 1), omega) iferr_return;
			value = ScalarMath("MULTIPLY_ADD", OctaneValue::Of(fac), OctaneValue::Of(PERLIN_AMPLITUDE), OctaneValue::Of(0.5 - 0.5 * PERLIN_AMPLITUDE)) iferr_return;
			break;
		}
	}
	const OctaneValue power = PinNumber(shader, NOISE_POWER, NOISE_POWER_LINK, walk, 1.0) iferr_return;
	return NoiseOutput(value, GetFloatParameter(shader, NOISE_CONTRAST, 0.01), GetFloatParameter(shader, NOISE_GAMMA, 1.0),
		GetBoolParameter(shader, NOISE_INVERT, false), power);
}

maxon::Result<OctaneValue> OctaneShaders::TurbulenceTexture(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// Measured: with "Use turbulence" (the default) the Noise texture's type Turbulence (the same pixels at one octave), without it its
	// Perlin noise; its octaves a real taken whole (2.5 renders as 2); its offset moves the pattern (another pattern of the same kind,
	// translated as a move of the coordinates).
	NotTranslated(FormatString("the Octane node \"@\" in @ is translated as a look-alike: Blender's texture with Octane's mean, spread and feature size, not "
		"Octane's pattern.", shader->GetTypeName(), maxon::String(walk.channel)));
	const maxon::Int octaves = maxon::ClampValue(maxon::Int(GetFloatParameter(shader, TURB_OCTAVES, 3.0)), maxon::Int(1), maxon::Int(16));
	const maxon::Float64 omega = maxon::ClampValue(Plain(*this, shader, TURB_OMEGA, TURB_OMEGA_LINK, 0.5, "omega", walk.channel), 0.0, 1.0);
	const maxon::Float64 offset = Plain(*this, shader, TURB_OFFSET, TURB_OFFSET_LINK, 0.0, "offset", walk.channel);
	for (maxon::Int32 axis = 0; axis < 3; ++axis)
	{
		if (GetFloatParameter(shader, TURB_SCALE_X + axis, 1.0) != 1.0)
			NotTranslated(FormatString("the hidden scale of a Turbulence texture in @ is not translated.", maxon::String(walk.channel)));
	}
	const NodeOutput uv = ProceduralUv(shader, TURB_TRANSFORM_LINK, TURB_PROJECTION_LINK, walk) iferr_return;
	const NodeOutput at = Scaled(_graph, uv, cinema::Vector(PERLIN_FREQUENCY), cinema::Vector(offset * 10.0)) iferr_return;
	OctaneValue value;
	if (GetBoolParameter(shader, TURB_USE_TURBULENCE, true))
	{
		value = OctaveSum(NOISE_TYPE_TURBULENCE, at, octaves, omega) iferr_return;
	}
	else
	{
		const NodeOutput fac = PerlinNoise(_graph, at, maxon::Float64(octaves - 1), omega) iferr_return;
		value = ScalarMath("MULTIPLY_ADD", OctaneValue::Of(fac), OctaneValue::Of(PERLIN_AMPLITUDE), OctaneValue::Of(0.5 - 0.5 * PERLIN_AMPLITUDE)) iferr_return;
	}
	const OctaneValue power = PinNumber(shader, TURB_POWER, TURB_POWER_LINK, walk, 1.0) iferr_return;
	return NoiseOutput(value, 0.0, GetFloatParameter(shader, TURB_GAMMA, 1.0), GetBoolParameter(shader, TURB_INVERT, false), power);
}

maxon::Result<OctaneValue> OctaneShaders::MarbleTexture(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// Measured: bands along V, 0.5 + 0.5 sin(10 (1 - v)) at a variance of 0 (Octane's V runs down the plane; a period of 0.63 of the UV
	// map, its peaks at v = 0.842 and 0.207: translated exactly), the phase disturbed by a noise of Octane's Perlin frequency, the more the
	// larger the variance (the feature size across the bands 0.112, 0.101, 0.060, 0.017 of a unit at 0, 0.25, 0.5, 1), with sharp creases.
	// Translated as the sine of 10 (1 - v) + MARBLE_TURBULENCE x variance x the Noise texture's turbulence of the octaves and omega
	// (OctaveSum), fitted to the mean, spread and feature size; the power a factor.
	NotTranslated(FormatString("the Octane node \"@\" in @ is translated as a look-alike: Blender's texture with Octane's mean, spread and feature size, not "
		"Octane's pattern.", shader->GetTypeName(), maxon::String(walk.channel)));
	const maxon::Float64 octaves = maxon::ClampValue(maxon::Floor(GetFloatParameter(shader, MARBLE_OCTAVES, 5.0)), 1.0, 16.0);
	const maxon::Float64 omega = maxon::ClampValue(Plain(*this, shader, MARBLE_OMEGA, MARBLE_OMEGA_LINK, 0.5, "omega", walk.channel), 0.0, 1.0);
	const maxon::Float64 variance = maxon::Max(0.0, Plain(*this, shader, MARBLE_VARIANCE, MARBLE_VARIANCE_LINK, 0.5, "variance", walk.channel));
	if (Plain(*this, shader, MARBLE_OFFSET, MARBLE_OFFSET_LINK, 0.0, "offset", walk.channel) != 0.0)
		NotTranslated(FormatString("the offset of a Marble texture in @ is not translated.", maxon::String(walk.channel)));
	for (maxon::Int32 axis = 0; axis < 3; ++axis)
	{
		if (GetFloatParameter(shader, MARBLE_SCALE_X + axis, 1.0) != 1.0)
			NotTranslated(FormatString("the hidden scale of a Marble texture in @ is not translated.", maxon::String(walk.channel)));
	}
	const NodeOutput uv = ProceduralUv(shader, MARBLE_TRANSFORM_LINK, MARBLE_PROJECTION_LINK, walk) iferr_return;
	const OctaneValue v = Component(OctaneValue::Of(uv), 1) iferr_return;
	OctaneValue phase = ScalarMath("MULTIPLY_ADD", v, OctaneValue::Of(-MARBLE_FREQUENCY), OctaneValue::Of(MARBLE_FREQUENCY)) iferr_return;
	if (variance > 0.0)
	{
		const NodeOutput at = Scaled(_graph, uv, cinema::Vector(PERLIN_FREQUENCY), cinema::Vector(0.0)) iferr_return;
		const OctaneValue turbulence = OctaveSum(NOISE_TYPE_TURBULENCE, at, maxon::Int(octaves), omega) iferr_return;
		phase = ScalarMath("MULTIPLY_ADD", turbulence, OctaneValue::Of(MARBLE_TURBULENCE * variance), phase) iferr_return;
	}
	const maxon::Int sine = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(sine, "operation", "SINE"_s);
	_graph.Link(phase.out, sine, "Value") iferr_return;
	const OctaneValue bands = ScalarMath("MULTIPLY_ADD", OctaneValue::Of(NodeOutput { sine, "Value"_s }), OctaneValue::Of(0.5), OctaneValue::Of(0.5)) iferr_return;
	const OctaneValue power = PinNumber(shader, MARBLE_POWER, MARBLE_POWER_LINK, walk, 1.0) iferr_return;
	return NoiseOutput(bands, 0.0, 1.0, false, power);
}

maxon::Result<OctaneValue> OctaneShaders::RidgedFractal(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// Measured: at its offset of 0 (the default) dark lines on a dark grey, Octane's Perlin noise squared (every pixel against the
	// Turbulence's of the same place) times 0.39 x the power (mean 0.023, spread 0.030 at the default power of 0.9; its octaves change
	// nothing then); larger offsets brighten it (0.5: 0.048, 1: 0.628 with bright lines). Blender's Ridged Multifractal at that offset and a
	// gain of 0 ((offset - |n|)^2: its first octave), times the power and a factor fitted per offset (0: 0.39, 0.5: 0.49, 1: 1.0). Octane's
	// octaves change nothing at offset 0 (as here) and refine the lines at 1 (the feature size 0.0154 against 0.0246 here); its
	// "lacunarity" (0..1) changed the spread at 0.25 (0.051 against 0.030): named.
	NotTranslated(FormatString("the Octane node \"@\" in @ is translated as a look-alike: Blender's texture with Octane's mean, spread and feature size, not "
		"Octane's pattern.", shader->GetTypeName(), maxon::String(walk.channel)));
	const maxon::Float64 octaves = maxon::ClampValue(maxon::Floor(GetFloatParameter(shader, RIDGED_OCTAVES, 3.0)), 1.0, 16.0);
	if (Plain(*this, shader, RIDGED_LACUNARITY, RIDGED_LACUNARITY_LINK, 0.5, "lacunarity", walk.channel) != 0.5)
		NotTranslated(FormatString("the lacunarity of a Ridged fractal texture in @ is not translated.", maxon::String(walk.channel)));
	const maxon::Float64 offset = maxon::Max(0.0, Plain(*this, shader, RIDGED_OFFSET, RIDGED_OFFSET_LINK, 0.0, "offset", walk.channel));
	for (maxon::Int32 axis = 0; axis < 3; ++axis)
	{
		if (GetFloatParameter(shader, RIDGED_SCALE_X + axis, 1.0) != 1.0)
			NotTranslated(FormatString("the hidden scale of a Ridged fractal texture in @ is not translated.", maxon::String(walk.channel)));
	}
	const NodeOutput uv = ProceduralUv(shader, RIDGED_TRANSFORM_LINK, RIDGED_PROJECTION_LINK, walk) iferr_return;
	const NodeOutput at = Scaled(_graph, uv, cinema::Vector(PERLIN_FREQUENCY), cinema::Vector(0.0)) iferr_return;
	const maxon::Int noise = _graph.Add("ShaderNodeTexNoise") iferr_return;
	_graph.SetProperty(noise, "noise_dimensions", "3D"_s);
	_graph.SetProperty(noise, "noise_type", "RIDGED_MULTIFRACTAL"_s);
	_graph.SetInput(noise, "Scale", 1.0);
	_graph.SetInput(noise, "Detail", octaves - 1.0);
	_graph.SetInput(noise, "Roughness", 0.5);
	_graph.SetInput(noise, "Lacunarity", 2.0);
	_graph.SetInput(noise, "Offset", offset);
	_graph.SetInput(noise, "Gain", 0.0);
	_graph.Link(at, noise, "Vector") iferr_return;
	const maxon::Float64 factor = offset <= 0.5 ? 0.39 + 0.2 * offset : (offset < 1.0 ? 0.49 + 1.02 * (offset - 0.5) : 1.0);
	const OctaneValue scaled = ScalarMath("MULTIPLY", OctaneValue::Of(NodeOutput { noise, "Fac"_s }), OctaneValue::Of(factor)) iferr_return;
	const OctaneValue power = PinNumber(shader, RIDGED_POWER, RIDGED_POWER_LINK, walk, 0.9) iferr_return;
	return NoiseOutput(scaled, 0.0, 1.0, false, power);
}

// Octane's Cinema 4D noise types (its own numbering, 0 Box to 30 Gaseous) as look-alikes (noise_lookalike.h): measured with Octane
// 2027.1-2.0.5 on planes of 96 cm at the defaults (5 octaves, lacunarity 2.1, gain 0.5, global scale 1; internal/o2n/probe_params.py,
// document "c4d"), fitted with Blender 5.2.3 (fit_blender.py). "finer" is the frequency per unit of the UV map at a global scale of 1:
// Blender's feature size over Octane's. The base is chosen by the look of each type (clouds, dark patches, bright lines, cells, squares).
// An fBM that takes the octaves is Blender's raw sum (mean 0, its spread 3.875 x the normalised one's at 5 octaves of roughness 0.5).
static const NoiseLook OCTANE_C4D_NOISES[] =
{
	{ 0, "Box", NOISE_BASE::FBM, false, 0.0, 11.80, 0.481, 0.084, 0.1243, 0.5 },
	{ 1, "Blistered Turbulence", NOISE_BASE::FBM, true, 0.0, 11.03, 0.480, 0.070, 0.2937, 0.0 },
	{ 2, "Buya", NOISE_BASE::PATCHES, true, 0.0, 21.1, 0.021, 0.027, 0.0427, 0.030 },
	{ 3, "Cell Noise", NOISE_BASE::CELLS, false, 0.0, 15.13, 0.505, 0.301, 0.277, 0.5 },
	{ 4, "Cranal", NOISE_BASE::FBM, true, 0.4, 15.55, 0.477, 0.064, 0.3081, 0.0 },
	{ 5, "Dents", NOISE_BASE::PATCHES, true, 0.0, 12.48, 0.109, 0.097, 0.0427, 0.030 },
	{ 6, "Displaced Turbulence", NOISE_BASE::FBM, true, 0.5, 13.51, 0.517, 0.037, 0.3146, 0.0 },
	{ 7, "FBM", NOISE_BASE::FBM, true, 0.0, 13.64, 0.486, 0.046, 0.2937, 0.0 },
	{ 8, "Hama", NOISE_BASE::SQUARED, true, 0.0, 22.72, 0.053, 0.080, 0.0802, 0.0621 },
	{ 9, "Luka", NOISE_BASE::FBM, true, 0.0, 24.44, 0.430, 0.210, 0.2937, 0.0 },
	{ 10, "Mod Noise", NOISE_BASE::CELLS, false, 0.0, 13.97, 0.485, 0.086, 0.277, 0.5 },
	{ 11, "Naki", NOISE_BASE::FBM, true, 0.3, 13.79, 0.360, 0.095, 0.3030, 0.0 },
	{ 12, "Noise", NOISE_BASE::FBM, false, 0.0, 10.79, 0.483, 0.086, 0.1243, 0.5 },
	{ 13, "Nutous", NOISE_BASE::FBM, true, 0.0, 25.22, 0.149, 0.113, 0.2937, 0.0 },
	{ 14, "Ober", NOISE_BASE::FBM, true, 0.0, 23.36, 0.400, 0.248, 0.2937, 0.0 },
	{ 15, "Pezo", NOISE_BASE::PATCHES, true, 0.0, 13.46, 0.216, 0.142, 0.0427, 0.030 },
	{ 16, "Poxo", NOISE_BASE::SQUARED, true, 0.0, 52.08, 0.085, 0.037, 0.0802, 0.0621 },
	{ 17, "Sema", NOISE_BASE::RIDGE, true, 0.0, 41.98, 0.257, 0.329, 0.281, 0.2986 },
	{ 18, "Stupl", NOISE_BASE::FBM, true, 0.0, 20.29, 0.526, 0.144, 0.2937, 0.0 },
	{ 19, "Turbulence", NOISE_BASE::FBM, true, 0.0, 10.86, 0.484, 0.056, 0.2937, 0.0 },
	{ 20, "VL Noise", NOISE_BASE::FBM, true, 0.8, 9.20, 0.495, 0.084, 0.3282, 0.0 },
	{ 21, "Wavy Turbulence", NOISE_BASE::FBM, true, 0.6, 9.07, 0.492, 0.083, 0.3208, 0.0 },
	{ 22, "Cell Voronoi", NOISE_BASE::VORONOI_CELLS, false, 0.0, 14.47, 0.528, 0.092, 0.283, 0.5 },
	{ 23, "Displaced Voronoi", NOISE_BASE::VORONOI_F1, false, 0.3, 11.63, 0.535, 0.189, 0.180, 0.5186 },
	{ 24, "Voronoi 1", NOISE_BASE::VORONOI_F1, false, 0.0, 12.68, 0.586, 0.153, 0.1748, 0.5186 },
	{ 25, "Voronoi 2", NOISE_BASE::VORONOI_F1, false, 0.0, 12.24, 0.743, 0.119, 0.1748, 0.5186 },
	{ 26, "Voronoi 3", NOISE_BASE::VORONOI_EDGE, false, 0.0, 10.71, 0.078, 0.067, 0.0941, 0.1247 },
	{ 27, "Zada", NOISE_BASE::FBM, true, 0.0, 33.14, 0.567, 0.110, 0.2937, 0.0 },
	{ 28, "Fire", NOISE_BASE::PATCHES, true, 0.0, 19.2, 0.060, 0.101, 0.0427, 0.030 },
	{ 29, "Electric", NOISE_BASE::FBM, true, 0.0, 8.82, 0.348, 0.163, 0.2937, 0.0 },
	{ 30, "Gaseous", NOISE_BASE::FBM, true, 0.0, 8.42, 0.259, 0.128, 0.2937, 0.0 },
};

maxon::Result<OctaneValue> OctaneShaders::CinemaNoise(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	const maxon::Int32 type = GetIntParameter(shader, C4DNOISE_TYPE, 0);
	const NoiseLook* look = nullptr;
	for (const NoiseLook& entry : OCTANE_C4D_NOISES)
	{
		if (entry.type == type)
			look = &entry;
	}
	if (!look)
	{
		NotTranslated(FormatString("a Cinema 4D noise node in @ has a noise type (@) that is not translated; the value Octane gives an empty input is used.",
			maxon::String(walk.channel), type));
		return OctaneValue();
	}
	NotTranslated(FormatString("the Cinema 4D noise node (@) in @ is translated as a look-alike: Blender's texture with Octane's mean, spread and feature size, "
		"not Cinema 4D's pattern.", maxon::String(look->name), maxon::String(walk.channel)));
	// Measured: the global scale and the relative scale make the features larger in proportion (2: twice; (2, 1, 1): twice along U); the
	// seed gives another pattern of the same kind (moved here, not Octane's); the power is a factor.
	const maxon::Float64 global = maxon::Max(1e-6, GetFloatParameter(shader, C4DNOISE_GLOBAL_SCALE, 1.0));
	const cinema::Vector relative = GetVectorParameter(shader, C4DNOISE_SCALE, cinema::Vector(1.0));
	const cinema::Vector frequency(look->finer / (global * maxon::Max(1e-6, relative.x)), look->finer / (global * maxon::Max(1e-6, relative.y)),
		look->finer / (global * maxon::Max(1e-6, relative.z)));
	const maxon::Float64 seed = maxon::Float64(GetIntParameter(shader, C4DNOISE_SEED, 0));
	const cinema::Vector seeded(maxon::FMod(seed * 7.13, 97.0), maxon::FMod(seed * 3.71, 89.0), maxon::FMod(seed * 5.37, 83.0));
	if (GetBoolParameter(shader, C4DNOISE_ABSOLUTE, false) || GetFloatParameter(shader, C4DNOISE_TIME, 0.0) != 0.0)
		NotTranslated(FormatString("the absolute values and the time of a Cinema 4D noise node in @ are not translated.", maxon::String(walk.channel)));
	const NodeOutput uv = ProceduralUv(shader, C4DNOISE_TRANSFORM_LINK, C4DNOISE_PROJECTION_LINK, walk) iferr_return;
	const NodeOutput at = Scaled(_graph, uv, frequency, seeded) iferr_return;
	// Measured on the type FBM: its spread grows with the octaves (1: 0.034, 5: 0.046), as Blender's sum without normalising does; a
	// larger gain makes the features larger and the spread smaller (0.8: 0.0282 and 0.033; 0.2: 0.0153 and 0.071), as a smaller roughness
	// does in Blender: roughness = 1 - gain.
	const NodeOutput pattern = NoiseLookValue(_graph, *look, at, GetFloatParameter(shader, C4DNOISE_OCTAVES, 5.0), GetFloatParameter(shader, C4DNOISE_LACUNARITY, 2.1),
		1.0 - maxon::ClampValue(GetFloatParameter(shader, C4DNOISE_GAIN, 0.5), 0.0, 1.0), true) iferr_return;
	const OctaneValue floor = ScalarMath("MAXIMUM", OctaneValue::Of(pattern), OctaneValue::Of(0.0)) iferr_return;
	const OctaneValue held = ScalarMath("MINIMUM", floor, OctaneValue::Of(1.0)) iferr_return;
	const OctaneValue power = PinNumber(shader, C4DNOISE_POWER, C4DNOISE_POWER_LINK, walk, 1.0) iferr_return;
	return NoiseOutput(held, 0.0, 1.0, false, power);
}

maxon::Result<OctaneValue> OctaneShaders::SineWave(cinema::BaseShader* shader, const Walk& walk, maxon::Int32 type)
{
	iferr_scope;
	// Measured (probe_cheap.py): one period across the UV map along U: the sine 0.5 + 0.5 sin(2 pi (u + offset)), the triangle |1 - 2 frac(u +
	// offset)| (1 at the left edge, 0 in the middle), the saw frac(u + offset); the offset a texture linked in, in turns (0.25 moves the
	// sine's peak to u = 0). Its Transform as Checks' about the origin: a scale of 0.5 gives two periods, a turn of 90 degrees runs the
	// wave along V (every sampled point within 0.01).
	const NodeOutput uv = ProceduralUv(shader, SINEWAVE_TRANSFORM_LINK, SINEWAVE_PROJECTION_LINK, walk) iferr_return;
	const OctaneValue first = Component(OctaneValue::Of(uv), 0) iferr_return;
	const NodeOutput u = first.out;
	const OctaneValue offset = Pin(shader, SINEWAVE_OFFSET, walk, cinema::Vector(0.0)) iferr_return;
	OctaneValue phase = OctaneValue::Of(u);
	if (!offset.IsConstant() || offset.value.x != 0.0)
	{
		OctaneValue gray = offset;
		if (!offset.IsConstant())
		{
			gray = Dot(offset, Luminance()) iferr_return;
		}
		phase = ScalarMath("ADD", phase, gray) iferr_return;
	}
	if (type == 0)
	{
		const OctaneValue angle = ScalarMath("MULTIPLY", phase, OctaneValue::Of(maxon::PI2)) iferr_return;
		const maxon::Int sine = _graph.Add("ShaderNodeMath") iferr_return;
		_graph.SetProperty(sine, "operation", "SINE"_s);
		_graph.Link(angle.out, sine, "Value") iferr_return;
		return ScalarMath("MULTIPLY_ADD", OctaneValue::Of(NodeOutput { sine, "Value"_s }), OctaneValue::Of(0.5), OctaneValue::Of(0.5));
	}
	const maxon::Int fract = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(fract, "operation", "FRACT"_s);
	_graph.Link(phase.out, fract, "Value") iferr_return;
	const OctaneValue saw = OctaneValue::Of(NodeOutput { fract, "Value"_s });
	if (type == 2)
		return saw;
	const OctaneValue line = ScalarMath("MULTIPLY_ADD", saw, OctaneValue::Of(-2.0), OctaneValue::Of(1.0)) iferr_return;
	return ScalarMath("ABSOLUTE", line);
}

} // namespace cyclesrender
