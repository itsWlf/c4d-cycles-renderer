// SPDX-License-Identifier: Apache-2.0
// Redshift's Standard Volume as Blender's Volume Coefficients (redshift_nodes.h, StandardVolume; 0.3.0, F13 W25), and the
// Volume Scalar and Color Attribute nodes that read a volume's grids by name. Measured against Redshift 2027.0.0 on a box
// of constant density lit and seen in known ways (internal/f13/probe_w25_units.py; the numbers are in
// docs/reference/c4d-sdk.md, "Redshift volume materials"):
//
// - Extinction, per centimetre of the scene's length whatever the document's unit and Redshift's Units Mode: D k, with
//   k = -ln(Transparency Color) / Depth (cm) per channel and D the density (the Channel's grid times Density).
// - Scattering: D k (1 - Transparency Color) Scatter Scale Scatter Color. It is not part of the extinction (a volume does
//   not grow more opaque with more scatter) and not clamped (a scale of 2 scatters twice as much). Its phase function in
//   the mode "Henyey-Greenstein" is Henyey-Greenstein times (1 + cos^2): Cornette-Shanks, Blender's Draine with alpha 1;
//   "Jendersie d'Eon" is Blender's Mie at the same diameter (micrometres).
// - Emission, per centimetre, not scaled by the density and absorbed by the extinction: Scale Color times the grid of its
//   Channel; as a black body that times 0.9665 sigma T^4 1e-6 / pi in the colour of Blender's Blackbody node (below 1000 K
//   the colour of 1000 K) scaled so that its largest ACEScg component is 1. With an empty Channel a wired Temperature emits
//   as if the channel were 1; an unwired one, and the colour mode, emit nothing.
//
// Blender's coefficients are per metre: everything per centimetre is multiplied by 100.

#include "c4d.h"
#include "maxon/graph_basics.h"
#include "maxon/nodesgraph.h"

#include "../scene/document_colors.h"
#include "material_export.h"
#include "redshift_nodes.h"

namespace cyclesrender
{

// Redshift's coefficients are per centimetre of the scene's real length, Blender's per metre.
static const maxon::Float64 PER_CENTIMETRE = 100.0;
// Redshift's black body, per centimetre and per unit of Scale (measured from 1000 K to 12000 K within 1 %): its largest ACEScg
// component is this times T^4. Blender's Principled Volume uses the same Stefan-Boltzmann term without the 0.9665.
static const maxon::Float64 BLACKBODY_SCALE = 0.9665 * 5.670373e-8 * 1e-6 / maxon::PI;
// Below this temperature Redshift's black body keeps the colour it has here (measured from 500 K on).
static const maxon::Float64 BLACKBODY_COLOUR_FROM = 1000.0;
// The darkest Transparency Color taken: a black one would stop every ray at once.
static const maxon::Float64 DARKEST_TRANSPARENCY = 1e-6;

// The text a string port holds.
static maxon::String PortString(const maxon::GraphNode& port)
{
	if (!port.IsValid())
		return maxon::String();
	ifnoerr (const maxon::Opt<const maxon::String&> text = port.GetEffectivePortValue<maxon::String>())
	{
		if (text)
			return *text;
	}
	return maxon::String();
}

// The rows of the matrix that takes a colour of the render space of @p colors to ACEScg.
static void AcescgRows(const DocumentColors& colors, cinema::Vector rows[3])
{
	const DocumentColors aces(nullptr);
	cinema::Matrix toRender;
	cinema::Matrix toAces;
	toRender.sqmat.v1 = colors.FromXyz(cinema::Vector(1.0, 0.0, 0.0));
	toRender.sqmat.v2 = colors.FromXyz(cinema::Vector(0.0, 1.0, 0.0));
	toRender.sqmat.v3 = colors.FromXyz(cinema::Vector(0.0, 0.0, 1.0));
	toAces.sqmat.v1 = aces.FromXyz(cinema::Vector(1.0, 0.0, 0.0));
	toAces.sqmat.v2 = aces.FromXyz(cinema::Vector(0.0, 1.0, 0.0));
	toAces.sqmat.v3 = aces.FromXyz(cinema::Vector(0.0, 0.0, 1.0));
	const cinema::Matrix renderToAces = toAces * ~toRender;
	for (maxon::Int i = 0; i < 3; ++i)
		rows[i] = cinema::Vector(renderToAces.sqmat.v1[i], renderToAces.sqmat.v2[i], renderToAces.sqmat.v3[i]);
}

maxon::Result<NodeOutput> RedshiftNodes::VolumeAttribute(const Source& source, const maxon::String& name, const maxon::Char* what)
{
	iferr_scope;
	const maxon::GraphNode& rs = source.node;
	const maxon::Bool color = name == "volumecolorattribute"_s;
	const maxon::GraphNode channelPort = Port(rs, "channel_name") iferr_return;
	const maxon::String channel = PortString(channelPort);
	if (channel.IsEmpty())
	{
		Warn(FormatString("a Volume @ Attribute node plugged into @ names no channel; the value set on the input is used.", color ? "Color"_s : "Scalar"_s,
			maxon::String(what)));
		return NodeOutput();
	}
	const cinema::Vector offset = VectorValue(rs, "pos_offset", cinema::Vector(0.0)) iferr_return;
	if (offset != cinema::Vector(0.0))
		Warn(FormatString("the Position Offset of a Volume Attribute node plugged into @ is not translated; the grid \"@\" is read where it is.", maxon::String(what), channel));
	// A grid of the volume by its name: Blender reads 0 where the volume has none (where Redshift gives the node's default).
	const maxon::Int attribute = _graph.Add("ShaderNodeAttribute") iferr_return;
	_graph.SetProperty(attribute, "attribute_type", "GEOMETRY"_s);
	_graph.SetProperty(attribute, "attribute_name", channel);
	if (color)
	{
		const cinema::Vector fallback = VectorValue(rs, "default_color", cinema::Vector(0.0)) iferr_return;
		if (fallback != cinema::Vector(0.0))
			Warn(FormatString("the Default Color of a Volume Color Attribute node plugged into @ is not translated; where the volume has no grid \"@\" it reads black.", maxon::String(what), channel));
		return NodeOutput { attribute, "Color"_s };
	}
	const maxon::Float64 fallback = Value(rs, "default_scalar", 0.0) iferr_return;
	if (fallback != 0.0)
		Warn(FormatString("the Default Value of a Volume Scalar Attribute node plugged into @ is not translated; where the volume has no grid \"@\" it reads 0.", maxon::String(what), channel));
	// Its remap, linear and not held to the new range (measured: a value beyond the old range maps beyond the new one).
	const maxon::Float64 oldMin = Setting(rs, "old_min", 0.0, what, " Volume Scalar Attribute") iferr_return;
	const maxon::Float64 oldMax = Setting(rs, "old_max", 1.0, what, " Volume Scalar Attribute") iferr_return;
	const maxon::Float64 newMin = Setting(rs, "new_min", 0.0, what, " Volume Scalar Attribute") iferr_return;
	const maxon::Float64 newMax = Setting(rs, "new_max", 1.0, what, " Volume Scalar Attribute") iferr_return;
	const NodeOutput value { attribute, "Fac"_s };
	if (oldMin == newMin && oldMax == newMax)
		return value;
	const maxon::Int remap = _graph.Add("ShaderNodeMapRange") iferr_return;
	_graph.SetProperty(remap, "clamp", false);
	_graph.Link(value, remap, "Value") iferr_return;
	_graph.SetInput(remap, "From Min", oldMin);
	_graph.SetInput(remap, "From Max", oldMax);
	_graph.SetInput(remap, "To Min", newMin);
	_graph.SetInput(remap, "To Max", newMax);
	return NodeOutput { remap, "Result"_s };
}

// The grid named @p channel, as a term.
static maxon::Result<RedshiftNodes::Term> Grid(NodeGraph& graph, const maxon::String& channel)
{
	iferr_scope;
	const maxon::Int attribute = graph.Add("ShaderNodeAttribute") iferr_return;
	graph.SetProperty(attribute, "attribute_type", "GEOMETRY"_s);
	graph.SetProperty(attribute, "attribute_name", channel);
	return RedshiftNodes::Term::Of(NodeOutput { attribute, "Fac"_s });
}

maxon::Result<RedshiftNodes::Term> RedshiftNodes::VolumeDensity(const maxon::GraphNode& node, const maxon::Char* what)
{
	iferr_scope;
	const maxon::GraphNode channelPort = Port(node, "density_name") iferr_return;
	const maxon::String channel = PortString(channelPort);
	const maxon::GraphNode densityPort = Port(node, "density") iferr_return;
	const maxon::Bool wired = IsWired(densityPort) iferr_return;
	const Term density = Input(node, "density", false, what, 0) iferr_return;
	if (channel.IsPopulated())
	{
		const Term grid = Grid(_graph, channel) iferr_return;
		return Math("MULTIPLY", grid, density);
	}
	if (!wired)
	{
		// Measured: Redshift renders such a volume's bounds black and opaque whatever the Density (0, 0.00001, 0.001).
		Warn("its Standard Volume has no Density Channel and nothing wired into Density (Redshift renders such a volume opaque); "
			"the Density value is used everywhere."_s);
	}
	return density;
}

maxon::Result<RedshiftNodes::Term> RedshiftNodes::BlackbodyRadiance(const Term& kelvin)
{
	iferr_scope;
	// The colour: Blender's Blackbody node (Redshift's colour within 0.5 % in red and green, 1 to 2 % in blue, 1000 K to 12000 K),
	// with Redshift's colour of 1000 K below that.
	const Term warm = Math("MAXIMUM", kelvin, Term::Number(BLACKBODY_COLOUR_FROM)) iferr_return;
	const maxon::Int blackbody = _graph.Add("ShaderNodeBlackbody") iferr_return;
	Set(blackbody, "Temperature", warm, true) iferr_return;
	const Term colour = Term::Of(NodeOutput { blackbody, "Color"_s });
	// Its largest ACEScg component, which Redshift's black body sets to the brightness.
	cinema::Vector rows[3];
	AcescgRows(_exporter.GetColors(), rows);
	Term largest;
	for (maxon::Int i = 0; i < 3; ++i)
	{
		const Term component = VMath("DOT_PRODUCT", colour, Term::Of(rows[i])) iferr_return;
		if (i == 0)
		{
			largest = component;
		}
		else
		{
			largest = Math("MAXIMUM", largest, component) iferr_return;
		}
	}
	// sigma T^4 (T squared twice: Blender's power of a negative base is not taken).
	const Term squared = Math("MULTIPLY", kelvin, kelvin) iferr_return;
	const Term fourth = Math("MULTIPLY", squared, squared) iferr_return;
	const Term brightness = Math("MULTIPLY", fourth, Term::Number(BLACKBODY_SCALE)) iferr_return;
	const Term factor = Math("DIVIDE", brightness, largest) iferr_return;
	return VMath("SCALE", colour, factor);
}

maxon::Result<RedshiftNodes::Term> RedshiftNodes::VolumeEmission(const maxon::GraphNode& node, const maxon::Char* what)
{
	iferr_scope;
	const Term none = Term::Of(cinema::Vector(0.0));
	const Term scale = Input(node, "emission_scale", false, what, 0) iferr_return;
	if (scale.IsConstant() && scale.value.x == 0.0)
		return none;
	const maxon::GraphNode channelPort = Port(node, "emission_name") iferr_return;
	const maxon::String channel = PortString(channelPort);
	const maxon::Float64 mode = Value(node, "blackbody_mode", 0.0) iferr_return;
	const maxon::Bool blackbody = mode == 0.0;
	const maxon::GraphNode kelvinPort = Port(node, "blackbody_temperature") iferr_return;
	const maxon::Bool kelvinWired = IsWired(kelvinPort) iferr_return;
	// Measured: without a Channel the colour mode emits nothing, and the black body only with a wired Temperature.
	if (channel.IsEmpty() && (!blackbody || !kelvinWired))
		return none;
	Term amount = Term::Number(PER_CENTIMETRE);
	if (channel.IsPopulated())
	{
		const Term grid = Grid(_graph, channel) iferr_return;
		amount = Math("MULTIPLY", grid, amount) iferr_return;
	}
	amount = Math("MULTIPLY", amount, scale) iferr_return;
	const Term tint = Input(node, "emission_tint", true, what, 0) iferr_return;
	Term emission = VMath("SCALE", tint, amount) iferr_return;
	if (!blackbody)
		return emission;
	const maxon::Float64 offset = Value(node, "blackbody_offset", 1.0) iferr_return;
	if (offset != 1.0)
		Warn(FormatString("the black body's Offset (@) of its Standard Volume is not translated; it is taken as 1.", offset));
	const Term kelvin = Input(node, "blackbody_temperature", false, what, 0) iferr_return;
	const Term radiance = BlackbodyRadiance(kelvin) iferr_return;
	return VMath("MULTIPLY", emission, radiance);
}

// What of a Standard Volume is not translated, named.
static void NameUntranslated(const RedshiftNodes& nodes, maxon::Float64 shadowScale, maxon::Float64 falloff, const cinema::Vector& displacement)
{
	if (shadowScale != 1.0)
		nodes.Warn(FormatString("the Shadow Density Scale (@) of its Standard Volume is not translated: Blender's shadows see the same density as the camera.", shadowScale));
	if (falloff != 0.0)
		nodes.Warn("the Multiscatter settings (Extinction Falloff) of its Standard Volume are not translated."_s);
	if (displacement != cinema::Vector(0.0))
		nodes.Warn("the Displacement of its Standard Volume is not translated."_s);
}

maxon::Result<NodeOutput> RedshiftNodes::StandardVolume(const maxon::GraphNode& node)
{
	iferr_scope;
	const maxon::Char* const what = "the Standard Volume";
	const Term density = VolumeDensity(node, what) iferr_return;

	// Extinction per metre at density 1, per channel.
	const maxon::GraphNode transparencyPort = Port(node, "transmittance_color") iferr_return;
	const maxon::GraphNode depthPort = Port(node, "depth") iferr_return;
	const maxon::Bool transparencyWired = IsWired(transparencyPort) iferr_return;
	const maxon::Bool depthWired = IsWired(depthPort) iferr_return;
	if (transparencyWired || depthWired)
		Warn("what is wired into the Transparency Color or Depth of its Standard Volume is not translated; their values are used."_s);
	const cinema::Vector transparency = VectorValue(node, "transmittance_color", cinema::Vector(0.5)) iferr_return;
	const maxon::Float64 depthValue = Value(node, "depth", 1.0) iferr_return;
	const maxon::Float64 depth = maxon::Max(depthValue, 1e-6);
	cinema::Vector extinction;
	cinema::Vector opacity;
	for (maxon::Int i = 0; i < 3; ++i)
	{
		const maxon::Float64 t = maxon::ClampValue(transparency[i], DARKEST_TRANSPARENCY, 1.0);
		extinction[i] = -maxon::Ln(t) / depth * PER_CENTIMETRE;
		opacity[i] = 1.0 - t;
	}

	// Scattering: extinction x (1 - Transparency Color) x Scale x Color; Blender's extinction is scattering plus absorption, so
	// the absorption is what is left of Redshift's extinction. Where Redshift scatters more than it extinguishes (which Blender
	// cannot) the scattering is held to the extinction: the extinction stays exact and the volume is a little darker there
	// (measured on RS_Parity_PyroSmoke's colours, blue 1.17: 0.85 of Redshift's light in blue, where a scattering kept whole and an
	// extinction grown with it gave 0.77 and a volume 3 % more opaque).
	const Term color = Input(node, "scatter_color", true, what, 0) iferr_return;
	const Term scale = Input(node, "scatter_scale", false, what, 0) iferr_return;
	const Term tinted = VMath("MULTIPLY", color, Term::Of(cinema::Vector(extinction.x * opacity.x, extinction.y * opacity.y, extinction.z * opacity.z))) iferr_return;
	const Term asked = VMath("SCALE", tinted, scale) iferr_return;
	Term scatter = asked;
	if (asked.IsConstant())
	{
		if (asked.value.x > extinction.x || asked.value.y > extinction.y || asked.value.z > extinction.z)
		{
			Warn("its Standard Volume scatters more light than it extinguishes (Scatter Scale x Color x (1 - Transparency Color) above 1), "
				"which Blender cannot: the scattering is held to the extinction, so the volume is a little darker there than in Redshift."_s);
		}
		scatter = Term::Of(cinema::Vector(maxon::Min(asked.value.x, extinction.x), maxon::Min(asked.value.y, extinction.y), maxon::Min(asked.value.z, extinction.z)));
	}
	else
	{
		scatter = VMath("MINIMUM", asked, Term::Of(extinction)) iferr_return;
	}
	const Term absorption = VMath("SUBTRACT", Term::Of(extinction), scatter) iferr_return;
	const Term scatterCoefficients = VMath("SCALE", scatter, density) iferr_return;
	const Term absorptionCoefficients = VMath("SCALE", absorption, density) iferr_return;
	const Term emission = VolumeEmission(node, what) iferr_return;

	const maxon::Int coefficients = _graph.Add("ShaderNodeVolumeCoefficients") iferr_return;
	const maxon::Float64 mode = Value(node, "anisotropy_mode", 0.0) iferr_return;
	const maxon::Float64 diameter = Value(node, "diameter", 5.0) iferr_return;
	const maxon::Float64 anisotropy = Value(node, "anisotropy", 0.0) iferr_return;
	if (mode == 1.0)
	{
		_graph.SetProperty(coefficients, "phase", "MIE"_s);
		_graph.SetInput(coefficients, "Diameter", diameter);
	}
	else
	{
		_graph.SetProperty(coefficients, "phase", "DRAINE"_s);
		_graph.SetInput(coefficients, "Alpha", 1.0);
		_graph.SetInput(coefficients, "Anisotropy", maxon::ClampValue(anisotropy, -0.99, 0.99));
	}
	if (_exporter.IsEevee() && !(scale.IsConstant() && scale.value.x == 0.0))
	{
		Warn("Eevee scatters a volume with Henyey-Greenstein's phase function; Redshift's (and Cycles') is Henyey-Greenstein times (1 + cos^2): "
			"across the light Eevee's volume is up to 1.33 times as bright, along it 0.67 times. Without Eevee's Volume Shadows (Render Settings, "
			"off by default) a lit volume does not shade itself and renders several times brighter."_s);
	}
	Set(coefficients, "Absorption Coefficients", absorptionCoefficients, false) iferr_return;
	Set(coefficients, "Scatter Coefficients", scatterCoefficients, false) iferr_return;
	Set(coefficients, "Emission Coefficients", emission, false) iferr_return;

	const maxon::Float64 shadowScale = Value(node, "shadow_density_scale", 1.0) iferr_return;
	const maxon::Float64 falloff = Value(node, "extinction_falloff", 0.0) iferr_return;
	const cinema::Vector displacement = VectorValue(node, "displacement", cinema::Vector(0.0)) iferr_return;
	NameUntranslated(*this, shadowScale, falloff, displacement);
	return NodeOutput { coefficients, "Volume"_s };
}

} // namespace cyclesrender
