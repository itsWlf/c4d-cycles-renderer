// SPDX-License-Identifier: Apache-2.0
// Octane's Volume Medium as Blender's Volume Coefficients (octane_nodes.h, OctaneShaders::Medium; 0.4.0, O6), the medium of Octane's
// volume object (scene/octane_volume.h). Each rule was measured against Octane's render on a box seen through its middle, at a fine
// "Volume step %" (docs/reference/c4d-sdk.md, "Octane", "Volumes"; the probes are internal/o5/probe_medium.py and probe_vdb.py).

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

maxon::Result<OctaneValue> OctaneShaders::VolumeRamp(cinema::BaseShader* ramp, const NodeOutput& value)
{
	iferr_scope;
	const cinema::GeData data = GetParameterData(ramp, VOLGRAD_GRADIENT);
	const cinema::Gradient* const gradient = static_cast<const cinema::Gradient*>(data.GetCustomDataTypeI(CUSTOMDATATYPE_GRADIENT));
	if (!gradient || gradient->GetKnotCount() < 1)
		return OctaneValue::Of(1.0);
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
		if (invert)
		{
			ramped = VectorMath("SUBTRACT", OctaneValue::Of(1.0), ramped) iferr_return;
		}
		absorption = VectorMath("MULTIPLY", absorption, ramped) iferr_return;
	}

	// Scattering: density x colour, extinguishing as the absorption does (measured: 0.5 alone leaves 0.607 through 1 m, with an
	// absorption of 0.5 0.368), its ramp as the emission's.
	OctaneValue scattering = MediumColor(medium, VOLMED_SCATTERING, VOLMED_SCATTERING_LINK, walk, "Scattering", cinema::Vector(0.0)) iferr_return;
	if (cinema::BaseShader* const ramp = GetShaderParameter(medium, VOLMED_SCATTERING_RAMP, doc))
	{
		const OctaneValue ramped = VolumeRamp(ramp, inputs.scattering) iferr_return;
		scattering = VectorMath("MULTIPLY", scattering, ramped) iferr_return;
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
			emission = VectorMath("MULTIPLY", color, OctaneValue::Of(power * EMISSION_PER_METRE)) iferr_return;
			if (cinema::BaseShader* const ramp = GetShaderParameter(medium, VOLMED_EMISSION_RAMP, doc))
			{
				const OctaneValue ramped = VolumeRamp(ramp, inputs.emission) iferr_return;
				emission = VectorMath("MULTIPLY", emission, ramped) iferr_return;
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

} // namespace cyclesrender
