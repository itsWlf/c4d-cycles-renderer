// SPDX-License-Identifier: Apache-2.0
// The Noise shader in the spaces Texture, Object and World as a look-alike (ShaderTranslator::NoiseShader, shader_translate.h;
// 0.4.0). Before, it was baked over the UV square in every space, which is not where Cinema 4D evaluates it. Blender has
// none of Cinema 4D's noise algorithms: each type becomes one of Blender's textures (noise_lookalike.h, the recipe Redshift's
// Maxon Noise and Octane's Cinema 4D noise share) in the shader's space, with the type's mean, spread and feature size as the
// Standard renderer renders them. The same kind of picture, not the same pixels. In the space UV (2D) the shader stays the
// exact baked picture; in Camera, Screen and Raster space, and in a channel that needs a picture (bump), it is baked and named.
//
// Measured with the Standard renderer of Cinema 4D 2027.0.0 on planes of 96 cm glowing with the shader, and fitted with
// Blender 5.2.3 (docs/reference/c4d-sdk.md, "Classic shaders: nodes around a baked leaf, and the Noise as a look-alike"):
//   Object    the point in the object's own axes, the object's scale left out (a plane scaled 2 shows features twice as large)
//   Texture   the point in the texture tag's axes times 100: with the tag's coordinates as made (size 100) the same picture
//             as Object, pixel for pixel, whatever the projection, offset and tiles; a size of 50 halves the features, a
//             position moves and a rotation turns them
//   World     the point in the world's axes
//   The global scale and the relative scale make the features larger in proportion; another seed is another pattern of the
//   same kind. The type Noise ignores the octaves; the others take them. Low and high clip stretch low..high to 0..1, then
//   the brightness adds, then the contrast spreads around 0.5 by 1 / (1 - contrast) (a negative one narrows by 1 + contrast),
//   then the value is held to 0..1 and mixes Color 1 (at 0) and Color 2 (clip 0.2..0.8 with brightness 0.1 and contrast 0.3:
//   mean 0.615; the other order would give 0.73).

#include "c4d.h"
#include "xslanoise.h"

#include "../scene/coords.h"
#include "../scene/parameters.h"
#include "material_export.h"
#include "noise_lookalike.h"
#include "shader_translate.h"

namespace cyclesrender
{

// SLA_NOISE_NOISE holds 2000 + the noise type (1 Box Noise to 30 Zada, the numbers of Cinema 4D's noise library).
static const maxon::Int32 NOISE_TYPE_OFFSET = 2000;

// The frequency of Blender's texture per document unit at a global scale of 1, as a factor on a look's "finer" (which is the
// frequency per unit of the UV map that Octane's Cinema 4D noise was fitted with, octane_noise.cpp: the types' feature sizes
// stand in the same proportions there). Fitted on the types' feature sizes in the Standard renderer.
static const maxon::Float64 NOISE_FREQUENCY_PER_UNIT = 0.01;

// The types as look-alikes (noise_lookalike.h), by the shader's own numbers (SLA_NOISE_NOISE is 2000 + these): the Blender
// texture, octaves and distortion as for Octane's Cinema 4D noise (the same algorithms, the base chosen by the look of each
// type), the mean and spread the Standard renderer shows at the defaults (5 octaves), and Blender's (an fBM that takes the
// octaves is Blender's raw sum).
static const NoiseLook CLASSIC_NOISES[] =
{
	{ 1, "Box Noise", NOISE_BASE::FBM, false, 0.0, 10.95, 0.505, 0.123, 0.1243, 0.5 },
	{ 2, "Blistered Turbulence", NOISE_BASE::FBM, true, 0.0, 7.59, 0.475, 0.123, 0.2937, 0.0 },
	{ 3, "Buya", NOISE_BASE::PATCHES, true, 0.0, 21.10, 0.094, 0.122, 0.0427, 0.030 },
	{ 4, "Cell Noise", NOISE_BASE::CELLS, false, 0.0, 8.19, 0.454, 0.328, 0.277, 0.5 },
	{ 5, "Cranal", NOISE_BASE::FBM, true, 0.4, 13.83, 0.448, 0.056, 0.3081, 0.0 },
	{ 6, "Dents", NOISE_BASE::PATCHES, true, 0.0, 5.87, 0.288, 0.261, 0.0427, 0.030 },
	{ 7, "Displaced Turbulence", NOISE_BASE::FBM, true, 0.5, 9.82, 0.508, 0.047, 0.3146, 0.0 },
	{ 8, "FBM", NOISE_BASE::FBM, true, 0.0, 9.44, 0.486, 0.148, 0.2937, 0.0 },
	{ 9, "Hama", NOISE_BASE::SQUARED, true, 0.0, 16.20, 0.132, 0.180, 0.0802, 0.0621 },
	{ 10, "Luka", NOISE_BASE::FBM, true, 0.0, 18.36, 0.387, 0.141, 0.2937, 0.0 },
	{ 11, "Mod Noise", NOISE_BASE::CELLS, false, 0.0, 10.48, 0.466, 0.146, 0.277, 0.5 },
	{ 12, "Naki", NOISE_BASE::FBM, true, 0.3, 7.35, 0.457, 0.136, 0.3030, 0.0 },
	{ 13, "Noise", NOISE_BASE::FBM, false, 0.0, 6.87, 0.498, 0.134, 0.1243, 0.5 },
	{ 14, "Nutous", NOISE_BASE::FBM, true, 0.0, 15.75, 0.192, 0.165, 0.2937, 0.0 },
	{ 15, "Ober", NOISE_BASE::FBM, true, 0.0, 28.10, 0.279, 0.170, 0.2937, 0.0 },
	{ 16, "Pezo", NOISE_BASE::PATCHES, true, 0.0, 10.48, 0.148, 0.084, 0.0427, 0.030 },
	{ 17, "Poxo", NOISE_BASE::SQUARED, true, 0.0, 39.12, 0.145, 0.073, 0.0802, 0.0621 },
	{ 19, "Sema", NOISE_BASE::RIDGE, true, 0.0, 41.98, 0.195, 0.300, 0.281, 0.2986 },
	{ 20, "Stupl", NOISE_BASE::FBM, true, 0.0, 20.29, 0.481, 0.115, 0.2937, 0.0 },
	{ 21, "Turbulence", NOISE_BASE::FBM, true, 0.0, 7.03, 0.493, 0.090, 0.2937, 0.0 },
	{ 22, "VL Noise", NOISE_BASE::FBM, true, 0.8, 7.36, 0.499, 0.131, 0.3282, 0.0 },
	{ 23, "Wavy Turbulence", NOISE_BASE::FBM, true, 0.6, 7.77, 0.490, 0.116, 0.3208, 0.0 },
	{ 24, "Cell Voronoi", NOISE_BASE::VORONOI_CELLS, false, 0.0, 9.29, 0.508, 0.127, 0.283, 0.5 },
	{ 25, "Displaced Voronoi", NOISE_BASE::VORONOI_F1, false, 0.3, 10.18, 0.566, 0.172, 0.180, 0.5186 },
	{ 26, "Sparse Convolution", NOISE_BASE::FBM, false, 0.0, 6.87, 0.475, 0.117, 0.1243, 0.5 },
	{ 27, "Voronoi 1", NOISE_BASE::VORONOI_F1, false, 0.0, 10.98, 0.561, 0.172, 0.1748, 0.5186 },
	{ 28, "Voronoi 2", NOISE_BASE::VORONOI_F1, false, 0.0, 10.09, 0.721, 0.149, 0.1748, 0.5186 },
	{ 29, "Voronoi 3", NOISE_BASE::VORONOI_EDGE, false, 0.0, 7.79, 0.162, 0.135, 0.0941, 0.1247 },
	{ 30, "Zada", NOISE_BASE::FBM, true, 0.0, 33.14, 0.610, 0.136, 0.2937, 0.0 },
};

maxon::Bool ShaderTranslator::IsNoiseLookAlike(cinema::BaseShader* shader)
{
	if (!shader || shader->GetType() != Xnoise)
		return false;
	const maxon::Int32 space = GetIntParameter(shader, SLA_NOISE_SPACE, SLA_NOISE_SPACE_TEXTURE);
	if (space != SLA_NOISE_SPACE_TEXTURE && space != SLA_NOISE_SPACE_OBJECT && space != SLA_NOISE_SPACE_WORLD)
		return false;
	const maxon::Int type = GetIntParameter(shader, SLA_NOISE_NOISE, NOISE_TYPE_OFFSET + 13) - NOISE_TYPE_OFFSET;
	for (const NoiseLook& entry : CLASSIC_NOISES)
	{
		if (entry.type == type)
			return true;
	}
	return false;
}

// A Math node of @p operation on @p a and one or two constants.
static maxon::Result<NodeOutput> MathWith(NodeGraph& graph, const maxon::Char* operation, const NodeOutput& a, maxon::Float64 b, maxon::Float64 c = 0.0)
{
	iferr_scope;
	const maxon::Int node = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(node, "operation", maxon::String(operation));
	graph.Link(a, node, "Value") iferr_return;
	graph.SetInput(node, "Value_001", b);
	graph.SetInput(node, "Value_002", c);
	return NodeOutput { node, "Value"_s };
}

maxon::Result<NodeOutput> ShaderTranslator::NoisePoint(maxon::Int32 space, const cinema::Vector& frequency, const cinema::Vector& shift)
{
	iferr_scope;
	cinema::BaseDocument* const doc = _exporter.GetDocument();
	// Blender's coordinates are metres; a document unit is this many of them.
	const maxon::Float64 unit = maxon::Max(1e-12, Coords::FromDocument(doc).GetScale());
	if (space == SLA_NOISE_SPACE_TEXTURE && _hasTextureAxes)
	{
		// The point in the tag's axes, times 100, component by component in Cinema 4D's order (as the projections read it,
		// material_export.cpp, TextureSpacePoint): Blender's object coordinates are Cinema 4D's with Y and Z swapped.
		const cinema::Matrix inverse = ~_textureAxes;
		const cinema::Vector alongX = inverse.sqmat * (cinema::Vector(1.0, 0.0, 0.0) / unit);
		const cinema::Vector alongY = inverse.sqmat * (cinema::Vector(0.0, 0.0, 1.0) / unit);
		const cinema::Vector alongZ = inverse.sqmat * (cinema::Vector(0.0, 1.0, 0.0) / unit);
		const maxon::Int coordinates = _graph.Add("ShaderNodeTexCoord") iferr_return;
		const maxon::Int combine = _graph.Add("ShaderNodeCombineXYZ") iferr_return;
		// Cinema 4D's X, Y, Z into Blender's X, Z, Y, as the plain case below lays them: a tag as made gives the picture Object gives.
		const maxon::Char* const sockets[3] = { "X", "Z", "Y" };
		for (maxon::Int k = 0; k < 3; ++k)
		{
			const maxon::Int dot = _graph.Add("ShaderNodeVectorMath") iferr_return;
			_graph.SetProperty(dot, "operation", "DOT_PRODUCT"_s);
			_graph.Link(NodeOutput { coordinates, "Object"_s }, dot, "Vector") iferr_return;
			_graph.SetInput(dot, "Vector_001", cinema::Vector(alongX[k], alongY[k], alongZ[k]) * (100.0 * frequency[k]));
			const NodeOutput moved = MathWith(_graph, "ADD", NodeOutput { dot, "Value"_s }, inverse.off[k] * 100.0 * frequency[k] + shift[k]) iferr_return;
			_graph.Link(moved, combine, sockets[k]) iferr_return;
		}
		return NodeOutput { combine, "Vector"_s };
	}
	// Object (and Texture under a tag as made, which is the same picture) and World: the axes are Cinema 4D's with Y and Z
	// swapped, so the frequencies are swapped instead of the coordinates.
	NodeOutput point;
	if (space == SLA_NOISE_SPACE_WORLD)
	{
		const maxon::Int geometry = _graph.Add("ShaderNodeNewGeometry") iferr_return;
		point = NodeOutput { geometry, "Position"_s };
	}
	else
	{
		const maxon::Int coordinates = _graph.Add("ShaderNodeTexCoord") iferr_return;
		point = NodeOutput { coordinates, "Object"_s };
	}
	const maxon::Int scaled = _graph.Add("ShaderNodeVectorMath") iferr_return;
	_graph.SetProperty(scaled, "operation", "MULTIPLY_ADD"_s);
	_graph.Link(point, scaled, "Vector") iferr_return;
	_graph.SetInput(scaled, "Vector_001", cinema::Vector(frequency.x, frequency.z, frequency.y) / unit);
	_graph.SetInput(scaled, "Vector_002", cinema::Vector(shift.x, shift.z, shift.y));
	return NodeOutput { scaled, "Vector"_s };
}

maxon::Result<NodeOutput> ShaderTranslator::NoiseShader(cinema::BaseShader* shader)
{
	iferr_scope;

	const maxon::Int32 space = GetIntParameter(shader, SLA_NOISE_SPACE, SLA_NOISE_SPACE_TEXTURE);
	if (space != SLA_NOISE_SPACE_TEXTURE && space != SLA_NOISE_SPACE_OBJECT && space != SLA_NOISE_SPACE_WORLD)
		return NodeOutput();
	const maxon::Int type = GetIntParameter(shader, SLA_NOISE_NOISE, NOISE_TYPE_OFFSET + 13) - NOISE_TYPE_OFFSET;
	const NoiseLook* look = nullptr;
	for (const NoiseLook& entry : CLASSIC_NOISES)
	{
		if (entry.type == type)
			look = &entry;
	}
	// A type without a look-alike is baked, and named there (MaterialExporter::GetBakedImageId).
	if (!look)
		return NodeOutput();
	const maxon::Char* const spaceName = space == SLA_NOISE_SPACE_TEXTURE ? "Texture" : space == SLA_NOISE_SPACE_OBJECT ? "Object" : "World";
	const maxon::Char* const texture = look->base == NOISE_BASE::CELLS ? "White Noise Texture"
		: (look->base == NOISE_BASE::VORONOI_F1 || look->base == NOISE_BASE::VORONOI_EDGE || look->base == NOISE_BASE::VORONOI_CELLS) ? "Voronoi Texture" : "Noise Texture";
	_exporter.GetWriter().Warn(FormatString("Material \"@\": the Noise shader (@, in @ space) in the @ channel is rendered as a look-alike: Blender's @ in that space with the "
		"type's mean, spread and feature size, not Cinema 4D's pattern.", _materialName, maxon::String(look->name), maxon::String(spaceName), _channel, maxon::String(texture)));

	// Where: a larger global or relative scale, larger features; the seed moves the pattern (another seed, another pattern).
	const maxon::Float64 global = maxon::Max(1e-6, maxon::Abs(GetFloatParameter(shader, SLA_NOISE_GLOBAL_SCALE, 1.0)));
	const cinema::Vector relative = GetVectorParameter(shader, SLA_NOISE_SCALE, cinema::Vector(1.0));
	const maxon::Float64 perUnit = NOISE_FREQUENCY_PER_UNIT * look->finer / global;
	const cinema::Vector frequency(perUnit / maxon::Max(1e-6, maxon::Abs(relative.x)), perUnit / maxon::Max(1e-6, maxon::Abs(relative.y)),
		perUnit / maxon::Max(1e-6, maxon::Abs(relative.z)));
	// (Three factors and prime moduli of the plugin's choosing, not Cinema 4D's: they only spread the seeds over the texture.)
	const maxon::Float64 seed = maxon::Float64(GetIntParameter(shader, SLA_NOISE_SEED, 665));
	const cinema::Vector seeded(maxon::FMod(seed * 7.13, 97.0), maxon::FMod(seed * 3.71, 89.0), maxon::FMod(seed * 5.37, 83.0));
	const NodeOutput at = NoisePoint(space, frequency, seeded) iferr_return;

	// The pattern, its values moved to the type's mean and spread. Lacunarity 2.1 and roughness 0.5 are the defaults of
	// Cinema 4D's noise where a node offers them (Octane's Cinema 4D noise, Redshift's Maxon Noise); the Noise shader has
	// no setting for either.
	NodeOutput value = NoiseLookValue(_graph, *look, at, GetFloatParameter(shader, SLA_NOISE_OCTAVES, 5.0), 2.1, 0.5, true) iferr_return;

	// The output settings, in the shader's order.
	const maxon::Float64 low = GetFloatParameter(shader, SLA_NOISE_LOW_CLIP, 0.0);
	const maxon::Float64 high = GetFloatParameter(shader, SLA_NOISE_HIGH_CLIP, 1.0);
	const maxon::Float64 brightness = GetFloatParameter(shader, SLA_NOISE_BRIGHTNESS, 0.0);
	const maxon::Float64 contrast = GetFloatParameter(shader, SLA_NOISE_CONTRAST, 0.0);
	if (low != 0.0 || high != 1.0)
	{
		const maxon::Float64 width = maxon::Max(1e-6, high - low);
		value = MathWith(_graph, "MULTIPLY_ADD", value, 1.0 / width, -low / width) iferr_return;
	}
	if (brightness != 0.0)
	{
		value = MathWith(_graph, "ADD", value, brightness) iferr_return;
	}
	const maxon::Float64 stretch = contrast >= 0.0 ? 1.0 / maxon::Max(1e-6, 1.0 - contrast) : maxon::Max(0.0, 1.0 + contrast);
	if (stretch != 1.0)
	{
		value = MathWith(_graph, "MULTIPLY_ADD", value, stretch, 0.5 - 0.5 * stretch) iferr_return;
	}
	const maxon::Int held = _graph.Add("ShaderNodeClamp") iferr_return;
	_graph.Link(value, held, "Value") iferr_return;
	_graph.SetInput(held, "Min", 0.0);
	_graph.SetInput(held, "Max", 1.0);
	value = NodeOutput { held, "Result"_s };

	const maxon::Bool moves = GetFloatParameter(shader, SLA_NOISE_ANI_SPEED, 0.0) != 0.0 ||
		(GetFloatParameter(shader, SLA_NOISE_SPEED, 0.0) != 0.0 && GetVectorParameter(shader, SLA_NOISE_MOVEMENT, cinema::Vector(0.0)) != cinema::Vector(0.0));
	if (GetFloatParameter(shader, SLA_NOISE_CYCLES, 0.0) != 0.0 || GetBoolParameter(shader, SLA_NOISE_ABSOLUTE, false) || moves)
	{
		_exporter.GetWriter().Warn(FormatString("Material \"@\": the cycles, the absolute values and the animation of the Noise shader in the @ channel are not translated.",
			_materialName, _channel));
	}

	// Color 1 where the value is 0, Color 2 where it is 1.
	const DocumentColors& colors = _exporter.GetColors();
	const cinema::Vector first = colors.Input(GetVectorParameter(shader, SLA_NOISE_COLOR1, cinema::Vector(0.0)));
	const cinema::Vector second = colors.Input(GetVectorParameter(shader, SLA_NOISE_COLOR2, cinema::Vector(1.0)));
	if (first == cinema::Vector(0.0) && second == cinema::Vector(1.0))
		return value;
	const maxon::Int mix = _graph.Add("ShaderNodeMix") iferr_return;
	_graph.SetProperty(mix, "data_type", "RGBA"_s);
	_graph.SetProperty(mix, "blend_type", "MIX"_s);
	_graph.SetProperty(mix, "clamp_factor", true);
	_graph.SetInput(mix, "A_Color", first);
	_graph.SetInput(mix, "B_Color", second);
	_graph.Link(value, mix, "Factor_Float") iferr_return;
	return NodeOutput { mix, "Result_Color"_s };
}

} // namespace cyclesrender
