// SPDX-License-Identifier: Apache-2.0
// Octane's Volume Medium as Blender's Volume Coefficients (octane_nodes.h, OctaneShaders::Medium; 0.4.0), the medium of Octane's
// volume object (scene/octane_volume.h). Each rule was measured against Octane's render on a box seen through its middle, at a fine
// "Volume step %" (docs/reference/c4d-sdk.md, "Octane", "Volumes").

#include "c4d.h"

#include "../scene/octane_ids.h"
#include "../scene/parameters.h"
#include "material_export.h"
#include "octane_nodes.h"

namespace cyclesrender
{

// The emission of a Texture Emission in a medium, per metre, per unit of the medium's density, the emission's power and colour and
// the grid it is mapped from (measured: through 1 m of a .vdb box at density 0.01, 0.05 and 0.1 it renders 0.0683, 0.341 and 0.683, at
// powers 1 and 2 and colours 0.1, 0.5 and 1 in proportion; not absorbed by itself; "Surface brightness" changes nothing).
static const maxon::Float64 EMISSION_PER_METRE = 6.83;

// A Texture Emission in a medium inside a surface (a Scattering or Volume Medium), per metre and per unit of its power and colour
// (measured inside a glass cube and a Null material alike: power 0.01 renders 0.0700 through 1 m, 0.140 through 2 m, 0.035 through 50 cm,
// at densities 0.01, 0.05 and 1 alike; a colour in proportion; the document's unit changes nothing). Not times the density, unlike a
// volume object's.
static const maxon::Float64 SURFACE_EMISSION_PER_METRE = 7.0;

maxon::Result<OctaneValue> OctaneShaders::VolumeRamp(cinema::BaseShader* ramp, const NodeOutput& value)
{
	iferr_scope;
	if (!ramp || ramp->GetType() != OCTANE_VOLUME_GRADIENT)
	{
		if (ramp)
			NotTranslated(FormatString("the \"@\" linked as a ramp of its medium is not translated (only a Volume Gradient linked directly is); the medium has no "
				"ramp there.", ramp->GetTypeName()));
		return OctaneValue();
	}
	const cinema::GeData data = GetParameterData(ramp, VOLGRAD_GRADIENT);
	const cinema::Gradient* const gradient = static_cast<const cinema::Gradient*>(data.GetCustomDataTypeI(CUSTOMDATATYPE_GRADIENT));
	if (!gradient || gradient->GetKnotCount() < 1)
		return OctaneValue();
	// Its place: the value over the maximum (measured on a .vdb box whose grids are 1: a black-to-white ramp of maximum 2 halves the
	// emission and the scattering, of maximum 4 quarters them), held at the ends.
	const maxon::Float64 maximum = maxon::Max(GetFloatParameter(ramp, VOLGRAD_MAX, 10.0), 1e-6);
	OctaneValue t = OctaneValue::Of(1.0 / maximum);
	if (value.IsValid())
	{
		t = ScalarMath("DIVIDE", OctaneValue::Of(value), OctaneValue::Of(maximum)) iferr_return;
		t = ScalarMath("MINIMUM", t, OctaneValue::Of(1.0)) iferr_return;
		t = ScalarMath("MAXIMUM", t, OctaneValue::Of(0.0)) iferr_return;
	}
	if (GetIntParameter(ramp, VOLGRAD_SPACE, 0) == 1)
		NotTranslated("a Volume Gradient interpolates in a perceptual space, which is translated as the physical one."_s);
	return GradientRamp(gradient, GetIntParameter(ramp, VOLGRAD_INTERPOLATION, 1), t);
}

maxon::Result<OctaneValue> OctaneShaders::MediumColor(cinema::BaseShader* medium, maxon::Int32 valueId, maxon::Int32 linkId, const Walk& walk,
	const maxon::Char* channel, const cinema::Vector& fallback)
{
	iferr_scope;
	const cinema::Vector value = GetVectorParameter(medium, valueId, fallback);
	cinema::BaseShader* const linked = GetShaderParameter(medium, linkId, _exporter.GetDocument());
	if (!linked)
		return OctaneValue::Of(value);
	// A linked shader replaces the colour (measured: an RGB Spectrum of 0.2 in the absorption, of 0.25 in the scattering). A Cinema 4D
	// shader would be read on a UV map, which a volume has not.
	if (!IsOctaneShader(linked->GetType()))
	{
		NotTranslated(FormatString("the Cinema 4D shader \"@\" in the medium's @ is not translated; its colour is used.", linked->GetName(), maxon::String(channel)));
		return OctaneValue::Of(value);
	}
	const OctaneValue read = Evaluate(linked, walk) iferr_return;
	if (!read.valid)
		return OctaneValue::Of(value);
	if (!read.IsConstant() && !walk.lookup.IsValid())
	{
		NotTranslated(FormatString("a texture in the medium's @ is not read where the volume has no place to look it up; its colour is used.",
			maxon::String(channel)));
		return OctaneValue::Of(value);
	}
	return read;
}

maxon::Result<NodeOutput> OctaneShaders::Medium(cinema::BaseShader* medium, const OctaneMediumInputs& inputs)
{
	iferr_scope;
	// Without a medium Octane renders the Volume Medium's defaults (measured: a fog volume without one leaves 0.0198 through 1 m at
	// the default step, as one with a new Volume Medium of density 100); the readings below fall back to them.
	if (medium && medium->GetType() != OCTANE_VOLUME_MEDIUM)
	{
		NotTranslated(FormatString("its medium \"@\" (@) is not translated; only the Volume Medium is.", medium->GetName(), medium->GetTypeName()));
		return NodeOutput();
	}
	cinema::BaseDocument* const doc = _exporter.GetDocument();
	Walk walk;
	walk.colorData = true;
	walk.channel = "the medium";
	walk.lookup = inputs.lookup;
	walk.depth = 1;

	// Density, per metre whatever the document's unit (measured in centimetre, metre and millimetre documents alike).
	const maxon::Float64 density = GetFloatParameter(medium, VOLMED_DENSITY, 100.0);
	if (GetShaderParameter(medium, VOLMED_DENSITY_LINK, doc))
		NotTranslated("a texture in the medium's Density is not translated; the Density's value is used."_s);
	if (!medium)
		NotTranslated("it has no medium; Octane's default Volume Medium is used (density 100, absorption 0.5), as Octane renders it."_s);

	// Absorption: density x (1 - colour) with "Invert absorption" (on by default), else density x colour (measured: 0.5 and 0.2 inverted
	// leave 0.607 and 0.449 through 1 m at density 1, not inverted 0.607 and 0.819; per channel). Its ramp at the value over its maximum
	// is inverted with it (measured: maxima 2 and 4 on a grid of 1 leave 0.5 and 0.75 of the absorption).
	const maxon::Bool invert = GetBoolParameter(medium, VOLMED_INVERT, true);
	OctaneValue absorption = MediumColor(medium, VOLMED_ABSORPTION, VOLMED_ABSORPTION_LINK, walk, "Absorption", cinema::Vector(0.5)) iferr_return;
	if (invert)
	{
		absorption = VectorMath("SUBTRACT", OctaneValue::Of(1.0), absorption) iferr_return;
	}
	if (cinema::BaseShader* const ramp = GetShaderParameter(medium, VOLMED_ABSORPTION_RAMP, doc))
	{
		OctaneValue ramped = VolumeRamp(ramp, inputs.absorption) iferr_return;
		if (ramped.valid && invert)
		{
			ramped = VectorMath("SUBTRACT", OctaneValue::Of(1.0), ramped) iferr_return;
		}
		if (ramped.valid)
		{
			absorption = VectorMath("MULTIPLY", absorption, ramped) iferr_return;
		}
	}

	// Scattering: density x colour, extinguishing as the absorption does (measured: 0.5 alone leaves 0.607 through 1 m, with an
	// absorption of 0.5 0.368), its ramp as the emission's.
	OctaneValue scattering = MediumColor(medium, VOLMED_SCATTERING, VOLMED_SCATTERING_LINK, walk, "Scattering", cinema::Vector(0.0)) iferr_return;
	if (cinema::BaseShader* const ramp = GetShaderParameter(medium, VOLMED_SCATTERING_RAMP, doc))
	{
		const OctaneValue ramped = VolumeRamp(ramp, inputs.scattering) iferr_return;
		if (ramped.valid)
		{
			scattering = VectorMath("MULTIPLY", scattering, ramped) iferr_return;
		}
	}

	// Emission: a Texture Emission's power x colour (or its texture) x 6.83 per metre, times the density; its ramp at the value over the
	// maximum. A fog volume emits nothing in Octane (measured with each mapping and scale): the caller says so.
	OctaneValue emission = OctaneValue::Of(0.0);
	cinema::BaseShader* const emitter = GetShaderParameter(medium, VOLMED_EMISSION, doc);
	if (emitter && inputs.emits)
	{
		if (emitter->GetType() == OCTANE_TEXTURE_EMISSION)
		{
			const cinema::Vector plain = GetVectorParameter(emitter, TE_COLOR, cinema::Vector(0.025));
			OctaneValue color = Pin(emitter, TE_TEXTURE_LINK, walk, plain) iferr_return;
			if (!color.IsConstant() && !walk.lookup.IsValid())
			{
				NotTranslated("a texture in the emission of its medium is not read where the volume has no place to look it up; its colour is used."_s);
				color = OctaneValue::Of(plain);
			}
			if (GetShaderParameter(emitter, TE_POWER_LINK, doc))
				NotTranslated("a texture linked into the power of its medium's emission is not translated; the power's value is used."_s);
			const maxon::Float64 power = GetFloatParameter(emitter, TE_POWER, 100.0);
			// (Inside a surface not times the density: the coefficients below multiply by it, so it is divided out here.)
			const maxon::Float64 perMetre = inputs.surface ? SURFACE_EMISSION_PER_METRE / maxon::Max(density, 1e-9) : EMISSION_PER_METRE;
			emission = VectorMath("MULTIPLY", color, OctaneValue::Of(power * perMetre)) iferr_return;
			if (cinema::BaseShader* const ramp = GetShaderParameter(medium, VOLMED_EMISSION_RAMP, doc))
			{
				const OctaneValue ramped = VolumeRamp(ramp, inputs.emission) iferr_return;
				if (ramped.valid)
				{
					emission = VectorMath("MULTIPLY", emission, ramped) iferr_return;
				}
			}
		}
		else if (emitter->GetType() == OCTANE_BLACKBODY_EMISSION)
		{
			// Measured: dark at the node's temperature, a dim red that follows the grid's scale instead; not understood.
			NotTranslated("a Blackbody Emission in its medium is not translated (Octane takes its temperature from the volume's grids in a way "
				"not found); the volume emits nothing."_s);
		}
		else
		{
			NotTranslated(FormatString("the emission \"@\" of its medium is not translated; the volume emits nothing.", emitter->GetTypeName()));
		}
	}

	// The coefficients: density x colour x what the place gives (a grid times its scale, a texture), per metre, brought into the
	// render space as Octane's colours are.
	const auto coefficients = [this, density](const OctaneValue& color, const NodeOutput& factor) -> maxon::Result<NodeOutput>
	{
		iferr_scope;
		OctaneValue scaled = VectorMath("MULTIPLY", color, OctaneValue::Of(density)) iferr_return;
		if (factor.IsValid())
		{
			scaled = VectorMath("MULTIPLY", scaled, OctaneValue::Of(factor)) iferr_return;
		}
		if (scaled.IsConstant())
			return Constant(Color(scaled.value));
		return ToRenderSpace(scaled.out);
	};
	const maxon::Int node = _graph.Add("ShaderNodeVolumeCoefficients") iferr_return;
	const NodeOutput absorptionOut = coefficients(absorption, inputs.absorption) iferr_return;
	const NodeOutput scatteringOut = coefficients(scattering, inputs.scattering) iferr_return;
	_graph.Link(absorptionOut, node, "Absorption Coefficients") iferr_return;
	_graph.Link(scatteringOut, node, "Scatter Coefficients") iferr_return;
	if (!(emission.IsConstant() && emission.value == cinema::Vector(0.0)))
	{
		const NodeOutput emissionOut = coefficients(emission, inputs.emission) iferr_return;
		_graph.Link(emissionOut, node, "Emission Coefficients") iferr_return;
	}
	else
	{
		_graph.SetInput(node, "Emission Coefficients", cinema::Vector(0.0));
	}

	// The phase: Henyey-Greenstein of the medium's phase (measured: at 0 the same light scattered back, across and forward; at 0.5
	// 0.20, 0.55 and 5.1 times that, Henyey-Greenstein's 0.22, 0.54 and 6.0 within the light's own spread; -0.5 mirrors it).
	_graph.SetProperty(node, "phase", "HENYEY_GREENSTEIN"_s);
	_graph.SetInput(node, "Anisotropy", maxon::ClampValue(GetFloatParameter(medium, VOLMED_PHASE, 0.0), -0.99, 0.99));
	if (GetShaderParameter(medium, VOLMED_PHASE_LINK, doc))
		NotTranslated("a texture in the medium's Phase is not translated; the Phase's value is used."_s);

	// What changes Octane's own result but has no counterpart: the medium is translated as Octane renders it at a fine step.
	if (GetFloatParameter(medium, VOLMED_SINGLE_SCATTER, 1.0) != 1.0)
		NotTranslated("the medium's \"Single scatter amount\" is not translated."_s);
	if (GetFloatParameter(medium, VOLMED_PADDING, 0.0) != 0.0)
		NotTranslated("the medium's \"Volume padding\" is not translated."_s);
	if (GetFloatParameter(medium, VOLMED_STEP_INCREASE, 0.0) != 0.0)
		NotTranslated("the medium's \"Ray step increase factor\" is not translated."_s);
	return NodeOutput { node, "Volume"_s };
}

//----------------------------------------------------------------------------------------
// Media inside a surface (0.4.0)
//----------------------------------------------------------------------------------------


// The Random Walk medium's bias as Blender's subsurface anisotropy: -0.5 at its default of 0.5, where the albedo (WalkAlbedo) was fitted,
// and 1.6 times its change from there the other way, held to -0.95..0.95 (fitted on glass balls of albedo 0.5 under a uniform white:
// Octane renders bias 0, 0.5 and 1 as 0.108, 0.224 and 0.347; Blender's anisotropy 0 and -1 give 0.166 and 0.291 there; a look-alike).
static maxon::Float64 WalkAnisotropy(maxon::Float64 bias)
{
	return maxon::ClampValue(-0.5 + 1.6 * (0.5 - bias), -0.95, 0.95);
}

// Blender's subsurface colour (the Principled BSDF's Base Color with the Random Walk method) for a single-scatter albedo @p albedo at
// the anisotropy @p g: the inverse of Cycles' van de Hulst mapping (kernel/integrator/subsurface_random_walk.h, Blender 5.2), alpha =
// (1 - s^2) / (1 - g s^2) with s = 4.20863 c - sqrt(9.59217 + 41.6808 c + 17.7126 c^2) + 4.09712. Since 4.20863^2 = 17.7126 the
// square root squares away: with k = 4.09712 - s, c = (k^2 - 9.59217) / (41.6808 - 8.41726 k).
static maxon::Float64 SubsurfaceColorOfAlbedo(maxon::Float64 albedo, maxon::Float64 g)
{
	const maxon::Float64 alpha = maxon::ClampValue(albedo, 0.0, 0.999999);
	const maxon::Float64 s = maxon::Sqrt(maxon::Max(0.0, (1.0 - alpha) / maxon::Max(1e-9, 1.0 - g * alpha)));
	const maxon::Float64 k = 4.09712 - s;
	return maxon::ClampValue((k * k - 9.59217) / (41.6808 - 8.41726 * k), 0.0, 1.0);
}

// Octane's walk inside a surface ends after its kernel's "max. scatter depth" (8 by default), which darkens a medium of a high albedo
// (measured on a glass ball of 80 cm, density 100, bias 0.5, under a uniform white: albedo 0.2, 0.5, 0.8, 0.95 render 0.141, 0.224,
// 0.309, 0.338; at a depth of 256 the albedo 0.95 renders 0.549). Blender's walk has no such end, so the albedo is lowered to the one
// whose ball renders as Octane's at its default depth: 0.69 (1 - (1 - a)^1.6) (fitted on those four balls; a look-alike).
static maxon::Float64 WalkAlbedo(maxon::Float64 albedo)
{
	return 0.69 * (1.0 - maxon::Pow(1.0 - maxon::Clamp01(albedo), 1.6));
}

// A Scattering medium whose scattering coefficient reaches this (per metre: a mean free path of 10 cm or less) is translated as subsurface
// scattering, since Blender's volume with its default of no volume bounces scatters a dense medium once only (measured: a glass ball of 80
// cm with a Scattering medium of density 100 and scattering 0.9 renders 0.27 in Octane, 0.06 as a volume).
static const maxon::Float64 DENSE_SCATTERING = 10.0;

maxon::Result<OctaneSurfaceMedium> OctaneShaders::SurfaceMedium(cinema::BaseShader* medium, maxon::Bool diffuseTransmission, maxon::Bool subsurface)
{
	iferr_scope;
	OctaneSurfaceMedium result;
	if (!medium)
		return result;
	cinema::BaseDocument* const doc = _exporter.GetDocument();
	const maxon::Int32 type = medium->GetType();
	Walk walk;
	walk.colorData = true;
	walk.channel = "the medium";
	walk.depth = 1;

	if (type == OCTANE_RANDOM_WALK_MEDIUM && !subsurface)
	{
		// Nothing below the surface to scatter in: the caller says that it is left out, and what renders instead.
		result.subsurface = true;
		return result;
	}
	if (type == OCTANE_RANDOM_WALK_MEDIUM)
	{
		// Random Walk (measured on a glass ball of 80 cm and a slab of 10 cm against Octane at its default kernel): its density is the
		// extinction per metre (1: the ball nearly clear, 100: opaque); its radius scales the mean free path per channel but only below 1
		// (a grey radius of 1, 10 and 100 renders alike, 0.1 as a density ten times higher; a radius of (1, 0.25, 0.05) lets red through a
		// slab, green hardly, blue not); its bias makes it scatter backwards (0 renders a slab as an isotropic Scattering medium of the
		// same coefficients does, 0.5 and 1 let less through and reflect more). Its albedo is taken as the single-scatter albedo.
		const maxon::Float64 density = maxon::Max(GetFloatParameter(medium, RANDOMWALK_DENSITY, 100.0), 1e-4);
		const maxon::Float64 bias = maxon::Clamp01(GetFloatParameter(medium, RANDOMWALK_BIAS, 0.5));
		result.subsurface = true;
		result.anisotropy = WalkAnisotropy(bias);
		cinema::Vector radius(GetFloatParameter(medium, RANDOMWALK_RADIUS, 1.0));
		if (cinema::BaseShader* const linked = GetShaderParameter(medium, RANDOMWALK_RADIUS_LINK, doc))
		{
			const OctaneValue read = Evaluate(linked, walk) iferr_return;
			if (read.valid && read.IsConstant())
				radius = read.value;
			else if (read.valid)
				NotTranslated("a texture in its Random Walk medium's Radius is not translated; the Radius's value is used."_s);
		}
		// The mean free path in metres: min(radius, 1) / density per channel.
		const auto path = [density](maxon::Float64 r) { return maxon::Max(maxon::Min(r, 1.0), 1e-6) / density; };
		result.radius = cinema::Vector(path(radius.x), path(radius.y), path(radius.z));

		// The albedo: its value, or what is linked into it (looked up on the surface's UV map), turned into Blender's colour per channel.
		const cinema::Vector plain = GetVectorParameter(medium, RANDOMWALK_ALBEDO, cinema::Vector(0.5));
		OctaneValue albedo = OctaneValue::Of(plain);
		if (cinema::BaseShader* const linked = GetShaderParameter(medium, RANDOMWALK_ALBEDO_LINK, doc))
		{
			Walk surfaceWalk = walk;
			surfaceWalk.channel = "the Random Walk's albedo";
			const OctaneValue read = Evaluate(linked, surfaceWalk) iferr_return;
			if (read.valid)
				albedo = read;
		}
		const maxon::Float64 g = result.anisotropy;
		if (albedo.IsConstant())
		{
			result.color = Color(cinema::Vector(SubsurfaceColorOfAlbedo(WalkAlbedo(albedo.value.x), g), SubsurfaceColorOfAlbedo(WalkAlbedo(albedo.value.y), g),
				SubsurfaceColorOfAlbedo(WalkAlbedo(albedo.value.z), g)));
		}
		else
		{
			// The same per channel in nodes: a = WalkAlbedo(albedo), s = sqrt((1 - a) / (1 - g a)), k = 4.09712 - s, c = (k^2 - 9.59217) /
			// (41.6808 - 8.41726 k).
			OctaneValue channels[3];
			for (maxon::Int i = 0; i < 3; ++i)
			{
				OctaneValue a = Component(albedo, i) iferr_return;
				a = ScalarMath("SUBTRACT", OctaneValue::Of(1.0), a) iferr_return;
				a = ScalarMath("MAXIMUM", a, OctaneValue::Of(0.0)) iferr_return;
				a = ScalarMath("POWER", a, OctaneValue::Of(1.6)) iferr_return;
				a = ScalarMath("MULTIPLY_ADD", a, OctaneValue::Of(-0.69), OctaneValue::Of(0.69)) iferr_return;
				const OctaneValue over = ScalarMath("MULTIPLY_ADD", a, OctaneValue::Of(-g), OctaneValue::Of(1.0)) iferr_return;
				const OctaneValue under = ScalarMath("SUBTRACT", OctaneValue::Of(1.0), a) iferr_return;
				const OctaneValue ratio = ScalarMath("DIVIDE", under, over) iferr_return;
				const OctaneValue s = ScalarMath("SQRT", ratio) iferr_return;
				const OctaneValue k = ScalarMath("SUBTRACT", OctaneValue::Of(4.09712), s) iferr_return;
				const OctaneValue top = ScalarMath("MULTIPLY_ADD", k, k, OctaneValue::Of(-9.59217)) iferr_return;
				const OctaneValue bottom = ScalarMath("MULTIPLY_ADD", k, OctaneValue::Of(-8.41726), OctaneValue::Of(41.6808)) iferr_return;
				channels[i] = ScalarMath("DIVIDE", top, bottom) iferr_return;
			}
			const OctaneValue color = Combine(channels[0], channels[1], channels[2]) iferr_return;
			result.colorOut = ToRenderSpace(color.out) iferr_return;
			result.color = Color(cinema::Vector(SubsurfaceColorOfAlbedo(WalkAlbedo(plain.x), g), SubsurfaceColorOfAlbedo(WalkAlbedo(plain.y), g),
				SubsurfaceColorOfAlbedo(WalkAlbedo(plain.z), g)));
		}
		if (GetShaderParameter(medium, RANDOMWALK_DENSITY_LINK, doc))
			NotTranslated("a texture in its Random Walk medium's Density is not translated; the Density's value is used."_s);
		if (GetShaderParameter(medium, RANDOMWALK_BIAS_LINK, doc))
			NotTranslated("a texture in its Random Walk medium's Bias is not translated; the Bias's value is used."_s);
		NotTranslated("its Random Walk medium is translated as the surface's subsurface scattering, a look-alike."_s);
		return result;
	}

	if (type == OCTANE_ABSORPTION_MEDIUM || type == OCTANE_SCATTERING_MEDIUM)
	{
		const maxon::Bool scatters = type == OCTANE_SCATTERING_MEDIUM;
		// Per metre in every document unit (measured: density 1 with an absorption of 0.5 inverted leaves 0.613 of the white behind a
		// glass cube of 1 m in centimetre, metre and millimetre documents alike, 0.384 through 2 m, and 0.613 at the medium's steps of
		// 0.01, 0.1, 1 and 3: inside a surface the step does not change Octane's result).
		const maxon::Float64 density = GetFloatParameter(medium, scatters ? SCATTERING_DENSITY : ABSORPTION_DENSITY, 100.0);
		const maxon::Bool invert = GetBoolParameter(medium, scatters ? SCATTERING_INVERT : ABSORPTION_INVERT, true);
		const OctaneValue absorptionColor = MediumColor(medium, scatters ? SCATTERING_ABSORPTION : ABSORPTION_COLOR,
			scatters ? SCATTERING_ABSORPTION_LINK : ABSORPTION_LINK, walk, "Absorption", cinema::Vector(0.5)) iferr_return;
		const cinema::Vector absorbed = invert ? cinema::Vector(1.0) - absorptionColor.value : absorptionColor.value;
		cinema::Vector scattered(0.0);
		if (scatters)
		{
			const OctaneValue scatteringColor = MediumColor(medium, SCATTERING_COLOR, SCATTERING_COLOR_LINK, walk, "Scattering", cinema::Vector(0.0)) iferr_return;
			scattered = scatteringColor.value;
		}
		if (GetShaderParameter(medium, scatters ? SCATTERING_DENSITY_LINK : ABSORPTION_DENSITY_LINK, doc))
			NotTranslated("a texture in its medium's Density is not translated; the Density's value is used."_s);
		const maxon::Float64 phase = scatters ? maxon::ClampValue(GetFloatParameter(medium, SCATTERING_PHASE, 0.0), -0.99, 0.99) : 0.0;
		if (scatters && GetShaderParameter(medium, SCATTERING_PHASE_LINK, doc))
			NotTranslated("a texture in its medium's Phase is not translated; the Phase's value is used."_s);

		const maxon::Float64 scattering = density * maxon::Max(scattered.x, maxon::Max(scattered.y, scattered.z));
		if (subsurface && scatters && scattering > 0.0 && (diffuseTransmission || scattering >= DENSE_SCATTERING))
		{
			// Under a diffuse transmission, or dense, Octane's walk inside reads as subsurface scattering: the coefficients as Blender's
			// subsurface (single-scatter albedo s / (s + a) lowered as a Random Walk's, mean free path 1 / (density (s + a)) per channel), a
			// look-alike.
			result.subsurface = true;
			result.anisotropy = phase;
			cinema::Vector color;
			for (maxon::Int i = 0; i < 3; ++i)
			{
				const maxon::Float64 extinction = density * (scattered[i] + absorbed[i]);
				result.radius[i] = extinction > 0.0 ? 1.0 / extinction : 1e6;
				color[i] = SubsurfaceColorOfAlbedo(WalkAlbedo(extinction > 0.0 ? density * scattered[i] / extinction : 0.0), phase);
			}
			result.color = Color(color);
			if (GetShaderParameter(medium, SCATTERING_EMISSION, doc))
				NotTranslated("the emission of its dense Scattering medium is not translated."_s);
			if (GetFloatParameter(medium, SCATTERING_SINGLE_SCATTER, 1.0) != 1.0)
				NotTranslated("the medium's \"Single scatter amount\" is not translated."_s);
			NotTranslated("its Scattering medium (dense, or under a diffuse transmission) is translated as the surface's subsurface scattering, a look-alike."_s);
			return result;
		}

		const maxon::Int node = _graph.Add("ShaderNodeVolumeCoefficients") iferr_return;
		_graph.SetProperty(node, "phase", "HENYEY_GREENSTEIN"_s);
		_graph.SetInput(node, "Anisotropy", phase);
		_graph.SetInput(node, "Absorption Coefficients", Color(absorbed * density));
		_graph.SetInput(node, "Scatter Coefficients", Color(scattered * density));
		cinema::Vector emission(0.0);
		cinema::BaseShader* const emitter = scatters ? GetShaderParameter(medium, SCATTERING_EMISSION, doc) : nullptr;
		if (emitter && emitter->GetType() == OCTANE_TEXTURE_EMISSION)
		{
			const cinema::Vector plain = GetVectorParameter(emitter, TE_COLOR, cinema::Vector(0.025));
			const OctaneValue color = MediumColor(emitter, TE_COLOR, TE_TEXTURE_LINK, walk, "emission", plain) iferr_return;
			if (GetShaderParameter(emitter, TE_POWER_LINK, doc))
				NotTranslated("a texture linked into the power of its medium's emission is not translated; the power's value is used."_s);
			emission = color.value * GetFloatParameter(emitter, TE_POWER, 100.0) * SURFACE_EMISSION_PER_METRE;
		}
		else if (emitter)
		{
			NotTranslated(FormatString("the emission \"@\" of its medium is not translated; the medium emits nothing.", emitter->GetTypeName()));
		}
		_graph.SetInput(node, "Emission Coefficients", Color(emission));
		if (scatters && GetFloatParameter(medium, SCATTERING_SINGLE_SCATTER, 1.0) != 1.0)
			NotTranslated("the medium's \"Single scatter amount\" is not translated."_s);
		result.volume = NodeOutput { node, "Volume"_s };
		return result;
	}

	if (type == OCTANE_VOLUME_MEDIUM)
	{
		// As in a volume object without a grid, its emission as a Scattering medium's inside a surface (measured: density 1 with an absorption
		// of 0.5 leaves 0.613 of the white behind a glass cube of 1 m, as an Absorption medium does, at the steps 0.01 and 1 alike; in a Null
		// material 0.6065; a scattering of 0.5 extinguishes as the Scattering medium's; a Texture Emission of power 0.01 renders 0.070
		// through 1 m at density 0.05).
		OctaneMediumInputs inputs;
		inputs.surface = true;
		result.volume = Medium(medium, inputs) iferr_return;
		return result;
	}
	NotTranslated(FormatString("its medium \"@\" (@) is not translated; Absorption, Scattering, Random Walk and the Volume Medium are.", medium->GetName(), medium->GetTypeName()));
	return result;
}

} // namespace cyclesrender
