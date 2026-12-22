// SPDX-License-Identifier: Apache-2.0
// Octane's emissions, round edges and displacement for a material (octane_nodes.h): Blackbody and Texture Emission as the colour and
// strength of Blender's emission, Round Edges as Blender's Bevel node, the Displacement node as Blender's Displacement node (0.4.0).
// Measured against Octane's render (docs/reference/c4d-sdk.md, "Octane").

#include "c4d.h"

#include "../scene/coords.h"
#include "../scene/octane_ids.h"
#include "../scene/parameters.h"
#include "material_export.h"
#include "octane_nodes.h"

namespace cyclesrender
{

// What one watt of an emission with "Surface brightness" off gives per square metre of the object's own surface, as Blender's
// emission strength (measured: a Texture Emission of colour c and power P renders P c 2.2282 / A on planes of 0.09 to 0.81 m2,
// to 0.03 %; an object's scale does not change A).
static const maxon::Float64 POWER_PER_AREA = 2.2282;

namespace
{
// The CIE 1931 colour matching functions as Wyman, Sloan and Shirley's multi-lobe fit (2013), wavelength in nanometres.
maxon::Float64 Lobe(maxon::Float64 x, maxon::Float64 mu, maxon::Float64 below, maxon::Float64 above)
{
	const maxon::Float64 t = (x - mu) / (x < mu ? below : above);
	return maxon::Exp(-0.5 * t * t);
}

cinema::Vector MatchingFunctions(maxon::Float64 nm)
{
	return cinema::Vector(1.056 * Lobe(nm, 599.8, 37.9, 31.0) + 0.362 * Lobe(nm, 442.0, 16.0, 26.7) - 0.065 * Lobe(nm, 501.1, 20.4, 26.2),
		0.821 * Lobe(nm, 568.8, 46.9, 40.5) + 0.286 * Lobe(nm, 530.9, 16.3, 31.1),
		1.217 * Lobe(nm, 437.0, 11.8, 36.0) + 0.681 * Lobe(nm, 459.0, 26.0, 13.8));
}

// CIE XYZ of a black body at @p kelvin (Planck's law, 360 to 830 nm in steps of 1 nm), in arbitrary units.
cinema::Vector BlackbodyXyz(maxon::Float64 kelvin)
{
	const maxon::Float64 h = 6.62607015e-34, c = 2.99792458e8, k = 1.380649e-23;
	cinema::Vector xyz(0.0);
	for (maxon::Int nm = 360; nm <= 830; ++nm)
	{
		const maxon::Float64 lambda = maxon::Float64(nm) * 1e-9;
		const maxon::Float64 radiance = 2.0 * h * c * c / (lambda * lambda * lambda * lambda * lambda) / (maxon::Exp(h * c / (lambda * k * kelvin)) - 1.0);
		xyz += MatchingFunctions(maxon::Float64(nm)) * radiance;
	}
	return xyz;
}
}

// The colour of Octane's Blackbody Emission per unit of its power and efficiency, in linear Rec.709 (measured, 0.4.0, at 2000
// to 15000 K with "Surface brightness" on): with Normalize on, the black body's chromaticity (Planck's law through the CIE
// functions, within 1 to 3 % of Octane's per channel) at a luminance of 1.4143 + 123.4 / T (1.476 at 2000 K, 1.4315 at 6500 K,
// 1.4225 at 15000 K, fitted); with it off the same times Planck's luminance relative to 6500 K's, over 3.863 (within 1 % from
// 2000 to 15000 K, where Planck's luminance spans 1 : 77000).
cinema::Vector OctaneBlackbodyColor(maxon::Float64 kelvin, maxon::Bool normalize)
{
	kelvin = maxon::ClampValue(kelvin, 500.0, 25000.0);
	const cinema::Vector xyz = BlackbodyXyz(kelvin);
	if (xyz.y <= 0.0)
		return cinema::Vector(0.0);
	const cinema::Vector unit = xyz / xyz.y;
	cinema::Vector rec709(3.2404542 * unit.x - 1.5371385 * unit.y - 0.4985314 * unit.z, -0.9692660 * unit.x + 1.8760108 * unit.y + 0.0415560 * unit.z,
		0.0556434 * unit.x - 0.2040259 * unit.y + 1.0572252 * unit.z);
	rec709 = cinema::Vector(maxon::Max(rec709.x, 0.0), maxon::Max(rec709.y, 0.0), maxon::Max(rec709.z, 0.0));
	maxon::Float64 luminance = 1.4143 + 123.4 / kelvin;
	if (!normalize)
		luminance *= xyz.y / BlackbodyXyz(6500.0).y / 3.863;
	return rec709 * luminance;
}

maxon::Result<OctaneEmission> OctaneShaders::Emission(cinema::BaseShader* shader)
{
	iferr_scope;
	OctaneEmission emission;
	if (!shader)
		return emission;
	const maxon::Int32 type = shader->GetType();
	if (type != OCTANE_BLACKBODY_EMISSION && type != OCTANE_TEXTURE_EMISSION)
	{
		NotTranslated(FormatString("the \"@\" node in its emission is not translated; it does not emit.", shader->GetTypeName()));
		return emission;
	}
	Walk walk;
	walk.colorData = true;
	walk.channel = "Emission";
	cinema::BaseDocument* const doc = _exporter.GetDocument();
	const maxon::Bool blackbody = type == OCTANE_BLACKBODY_EMISSION;
	OctaneValue color;
	if (blackbody)
	{
		// The black body's colour times its "Texture" (the efficiency, 0.025 by default; a linked texture multiplies each channel:
		// measured with (0.05, 0.025, 0.0125), within 2 %).
		const cinema::Vector body = OctaneBlackbodyColor(GetFloatParameter(shader, BB_TEMPERATURE, 6500.0), GetBoolParameter(shader, BB_NORMALIZE, true));
		const OctaneValue efficiency = PinNumber(shader, BB_EFFICIENCY, BB_TEXTURE_LINK, walk, 0.025) iferr_return;
		color = VectorMath("MULTIPLY", efficiency, OctaneValue::Of(body)) iferr_return;
		if (GetShaderParameter(shader, BB_TEMPERATURE_LINK, doc))
			NotTranslated("a texture linked into the temperature of its Blackbody emission is not translated; the temperature's value is used."_s);
	}
	else
	{
		// The "Texture" colour (0.025 by default), or the texture linked in its place (measured: it replaces the colour).
		color = Pin(shader, TE_TEXTURE_LINK, walk, GetVectorParameter(shader, TE_COLOR, cinema::Vector(0.025))) iferr_return;
	}
	const maxon::Float64 power = GetFloatParameter(shader, blackbody ? BB_POWER : TE_POWER, 100.0);
	const maxon::Bool surfaceBrightness = GetBoolParameter(shader, blackbody ? BB_SURFACE_BRIGHTNESS : TE_SURFACE_BRIGHTNESS, false);
	const maxon::Bool doubleSided = GetBoolParameter(shader, blackbody ? BB_DOUBLE_SIDED : TE_DOUBLE_SIDED, false);
	if (GetShaderParameter(shader, blackbody ? BB_POWER_LINK : TE_POWER_LINK, doc))
		NotTranslated("a texture linked into the power of its emission is not translated; the power's value is used."_s);
	if (GetShaderParameter(shader, blackbody ? BB_DISTRIBUTION_LINK : TE_DISTRIBUTION_LINK, doc))
		NotTranslated("the distribution of its emission is not translated; it emits evenly in all directions."_s);
	if (GetBoolParameter(shader, blackbody ? BB_KEEP_INSTANCE_POWER : TE_KEEP_INSTANCE_POWER, false))
		NotTranslated("\"Keep instance power\" of its emission is not translated; each copy emits as the object does."_s);
	if (!GetBoolParameter(shader, blackbody ? BB_CAST_SHADOWS : TE_CAST_SHADOWS, true))
		NotTranslated("\"Cast shadows\" off of its emission is not translated; it casts shadows."_s);
	if (!GetBoolParameter(shader, blackbody ? BB_VISIBLE_SCATTERING : TE_VISIBLE_SCATTERING, true))
		NotTranslated("\"Visible on scattering volumes\" off of its emission is not translated."_s);
	// Off, it matters only on a surface that is not opaque: the caller, which knows the opacity, names it.
	emission.transparent = GetBoolParameter(shader, blackbody ? BB_TRANSPARENT : TE_TRANSPARENT, blackbody);

	// The colour in the render space.
	if (color.IsConstant())
	{
		emission.color = Color(color.value);
	}
	else
	{
		emission.color = cinema::Vector(1.0);
		emission.colorOut = ToRenderSpace(color.out) iferr_return;
	}

	// The strength: with "Surface brightness" on the power is what a square metre emits (measured: colour c and power P render P c
	// seen face on); with it off it is spread over the object's own surface (POWER_PER_AREA), which each object sends with it.
	OctaneValue strength = OctaneValue::Of(power);
	if (!surfaceBrightness)
	{
		const maxon::Int attribute = _graph.Add("ShaderNodeAttribute") iferr_return;
		_graph.SetProperty(attribute, "attribute_type", "INSTANCER"_s);
		_graph.SetProperty(attribute, "attribute_name", maxon::String(OBJECT_SURFACE_AREA));
		_exporter.UseAttribute(maxon::String(OBJECT_SURFACE_AREA));
		strength = ScalarMath("DIVIDE", OctaneValue::Of(power * POWER_PER_AREA), OctaneValue::Of(NodeOutput { attribute, "Fac"_s })) iferr_return;
	}
	// One-sided unless "Double sided" (measured: the back of a plane renders black, with the switch as bright as the front).
	maxon::Int lightPath = NOTOK;
	if (!doubleSided)
	{
		const maxon::Int geometry = _graph.Add("ShaderNodeNewGeometry") iferr_return;
		const OctaneValue front = ScalarMath("SUBTRACT", OctaneValue::Of(1.0), OctaneValue::Of(NodeOutput { geometry, "Backfacing"_s })) iferr_return;
		strength = ScalarMath("MULTIPLY", strength, front) iferr_return;
	}
	// Not seen by diffuse or by glossy rays: Blender's light path says which ray it is.
	const maxon::Bool diffuse = GetBoolParameter(shader, blackbody ? BB_VISIBLE_DIFFUSE : TE_VISIBLE_DIFFUSE, true);
	const maxon::Bool specular = GetBoolParameter(shader, blackbody ? BB_VISIBLE_SPECULAR : TE_VISIBLE_SPECULAR, true);
	if (!diffuse || !specular)
	{
		lightPath = _graph.Add("ShaderNodeLightPath") iferr_return;
		if (!diffuse)
		{
			const OctaneValue hidden = ScalarMath("SUBTRACT", OctaneValue::Of(1.0), OctaneValue::Of(NodeOutput { lightPath, "Is Diffuse Ray"_s })) iferr_return;
			strength = ScalarMath("MULTIPLY", strength, hidden) iferr_return;
		}
		if (!specular)
		{
			const OctaneValue hidden = ScalarMath("SUBTRACT", OctaneValue::Of(1.0), OctaneValue::Of(NodeOutput { lightPath, "Is Glossy Ray"_s })) iferr_return;
			strength = ScalarMath("MULTIPLY", strength, hidden) iferr_return;
		}
	}
	emission.strength = strength.IsConstant() ? strength.value.x : 1.0;
	emission.strengthOut = strength.IsConstant() ? NodeOutput() : strength.out;
	emission.valid = true;
	return emission;
}

maxon::Result<NodeOutput> OctaneShaders::RoundEdges(cinema::BaseShader* shader, const NodeOutput& normal)
{
	iferr_scope;
	if (!shader)
		return NodeOutput();
	if (shader->GetType() != OCTANE_ROUND_EDGES)
	{
		NotTranslated(FormatString("the \"@\" node in its round edges is not translated.", shader->GetTypeName()));
		return NodeOutput();
	}
	const maxon::Int32 mode = GetIntParameter(shader, ROUND_MODE, 1);
	const maxon::Float64 radius = GetFloatParameter(shader, ROUND_RADIUS, 0.0);
	if (mode == 0 || radius <= 0.0)
		return NodeOutput();
	if (mode == 3 || mode == 4)
		NotTranslated("its round edges round convex or concave edges only, which is not translated; Blender's Bevel rounds both."_s);
	if (GetFloatParameter(shader, ROUND_ROUNDNESS, 1.0) != 1.0)
		NotTranslated("the roundness of its round edges is not translated; they are fully round."_s);
	if (GetBoolParameter(shader, ROUND_OTHERS, false))
		NotTranslated("\"Consider other objects\" of its round edges is not translated; only the object's own edges are rounded."_s);
	// Blender's Bevel node rounds the shading normal within the radius (Cycles only; Eevee shows the edges sharp): a look-alike.
	// The radius is in document units (measured on polished cubes of 80 cm between a white sky and a black floor: Octane's radii
	// of 2 and 5 round the edge's band as far as Blender's 0.02 and 0.05 m do, to a pixel of 1.2 cm, where 0.1 and 0.2 round less
	// than 0.025 m). Octane's band mirrors the sky further down before it turns, Blender's fades evenly: the half-way line lies up
	// to 2 cm apart at a radius of 5.
	const maxon::Int bevel = _graph.Add("ShaderNodeBevel") iferr_return;
	_graph.SetPropertyJson(bevel, "samples", FormatString("@", maxon::Int(maxon::ClampValue(GetFloatParameter(shader, ROUND_SAMPLES, 4.0), 2.0, 16.0))));
	_graph.SetInput(bevel, "Radius", Coords::FromDocument(_exporter.GetDocument()).Length(radius));
	if (normal.IsValid())
	{
		_graph.Link(normal, bevel, "Normal") iferr_return;
	}
	return NodeOutput { bevel, "Normal"_s };
}

maxon::Result<OctaneDisplacement> OctaneShaders::Displacement(cinema::BaseShader* shader)
{
	iferr_scope;
	OctaneDisplacement result;
	if (!shader)
		return result;
	if (shader->GetType() == OCTANE_DISPLACEMENT_MIXER)
	{
		NotTranslated("its Vertex Displacement Mixer is not translated; the surface is not displaced."_s);
		return result;
	}
	if (shader->GetType() != OCTANE_DISPLACEMENT)
	{
		NotTranslated(FormatString("the \"@\" node in its displacement is not translated; the surface is not displaced.", shader->GetTypeName()));
		return result;
	}
	cinema::BaseShader* const texture = GetShaderParameter(shader, DISPLACEMENT_TEXTURE, _exporter.GetDocument());
	if (!texture)
		return result;   // Octane moves nothing without a texture (measured)
	const maxon::Bool vertex = GetIntParameter(shader, DISPLACEMENT_TYPE, DISPLACEMENT_TYPE_TEXTURE) == DISPLACEMENT_TYPE_VERTEX;
	// Texture displacement takes an image only (measured: a Float texture moves nothing, and Octane's log counts no displaced triangles).
	const maxon::Int32 fed = texture->GetType();
	if (!vertex && (fed == OCTANE_REFSHADER || fed == OCTANE_WIRE_REROUTE || fed == OCTANE_SEND_REROUTE || fed == OCTANE_RECEIVE_REROUTE || fed == OCTANE_NODEGRAPH))
	{
		NotTranslated(FormatString("its texture displacement is fed through a \"@\", which is not followed there; the surface is not displaced (link the Image Texture "
			"itself).", texture->GetTypeName()));
		return result;
	}
	if (!vertex && fed != OCTANE_IMAGE_TEXTURE)
	{
		NotTranslated(FormatString("its texture displacement is fed by a \"@\", from which Octane displaces nothing (it takes an Image Texture); the surface is "
			"not displaced.", texture->GetTypeName()));
		return result;
	}
	if (vertex && GetIntParameter(shader, DISPLACEMENT_MAP_TYPE, 1) == 0)
	{
		NotTranslated("its vector displacement is not translated; the surface is not displaced."_s);
		return result;
	}
	// The texture's numbers (measured: an sRGB image of (200, 50, 50) moves as far as 0.78 of white, its stored red, not its decoded
	// 0.58; a grey of 0.5 half as far; a green image of (50, 200, 50) 0.18): its red channel, read as data whatever its colour space.
	const NodeOutput read = Translate(texture, false, "Displacement", true) iferr_return;
	if (!read.IsValid())
		return result;
	const maxon::Int separate = _graph.Add("ShaderNodeSeparateColor") iferr_return;
	_graph.Link(read, separate, "Color") iferr_return;

	// Along the normal by height x (value - mid level), the height in document units (measured: 5 in a centimetre document and 0.05 in
	// a metre document move a plane alike; a mid level of 0.5 keeps grey in place and moves black down as far as white up), times the
	// object's scale (measured: a plane scaled by 2 moves twice as far): Blender's Displacement node in object space.
	const maxon::Int node = _graph.Add("ShaderNodeDisplacement") iferr_return;
	_graph.SetProperty(node, "space", "OBJECT"_s);
	_graph.Link(NodeOutput { separate, "Red"_s }, node, "Height") iferr_return;
	_graph.SetInput(node, "Midlevel", GetFloatParameter(shader, DISPLACEMENT_MID, 0.0));
	_graph.SetInput(node, "Scale", Coords::FromDocument(_exporter.GetDocument()).Length(GetFloatParameter(shader, DISPLACEMENT_AMOUNT, 10.0)));
	result.displacement = NodeOutput { node, "Displacement"_s };

	// What Blender's displacement does otherwise: it moves the points the mesh has (with a bump between them), where Octane's texture
	// displacement builds its own fine surface over each polygon (measured: a step across a plane of one polygon renders as sharp as on
	// one of 50 x 50); its level of detail and filter changed nothing measured on a step.
	if (!vertex)
		NotTranslated("its texture displacement moves only the points the mesh has in Blender (with a bump between them), where Octane displaces finely "
			"over each polygon: subdivide the mesh for the detail."_s);
	if (GetIntParameter(shader, DISPLACEMENT_DIRECTION, 1) != 1)
		NotTranslated("the direction of its displacement (geometric or smoothed normal) is not translated; it follows the shading normal."_s);
	if (GetFloatParameter(shader, DISPLACEMENT_SHIFT, 0.0) != 0.0)
		NotTranslated("the shift of its displacement is not translated."_s);
	if (vertex && GetIntParameter(shader, DISPLACEMENT_SUBD_LEVEL, 0) > 0)
		NotTranslated("the subdivision level of its vertex displacement is not translated; the mesh is displaced as it is."_s);
	return result;
}

} // namespace cyclesrender
