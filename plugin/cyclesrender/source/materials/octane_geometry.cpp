// SPDX-License-Identifier: Apache-2.0
// Octane's textures that read the geometry around the shading point (octane_nodes.h): Dirt and Curvature as Blender's Ambient Occlusion
// (look-alikes, Cycles' rays; Eevee's is screen-space), W coordinate and Polygon side. Measured against Octane's render (0.4.0, O2 step 5;
// docs/reference/c4d-sdk.md, "Octane", "Dirt and Curvature"; the probes are internal/o2n/probe_dirt.py and probe_cheap.py).

#include "c4d.h"

#include "../scene/coords.h"
#include "../scene/octane_ids.h"
#include "../scene/parameters.h"
#include "material_export.h"
#include "octane_nodes.h"

namespace cyclesrender
{

// Dirt as occlusion (fitted on a cube of 100 cm on a floor at a radius of 100, probe_dirt.py): Octane's falls off faster with the
// distance to what occludes than Blender's Ambient Occlusion within the radius (4 cm from the cube's foot 0.611 against 0.541, 40 cm
// 0.888 against 0.779), as the mean of Blender's within the radius and within half of it to the power of 0.83 does (0.611 at 4 cm,
// 0.886 at 40 cm, 0.925 at 50 against 0.927).
static const maxon::Float64 DIRT_EXPONENT = 0.83;
// Curvature as occlusion (fitted on the same cube at a radius of 100): x the weighted occlusion inside the object (convex edges) within a
// quarter of the radius and within the whole radius, and outside it (concave edges) within a quarter; the value 1 - exp(-strength^2 x)
// (Octane's strength measured so: 0.5, 1 and 2 give 1 - exp(-s^2 x) of one x at every distance from an edge).
static const maxon::Float64 CURVATURE_REACH = 0.25;
static const maxon::Float64 CURVATURE_CONVEX = 0.44, CURVATURE_CONVEX_FAR = 0.144, CURVATURE_CONCAVE = 0.26;

// Blender's Ambient Occlusion node within @p distance metres: its "AO" (1 where nothing is near).
static maxon::Result<NodeOutput> Occlusion(NodeGraph& graph, maxon::Float64 distance, maxon::Bool inside, maxon::Bool local)
{
	iferr_scope;
	const maxon::Int ao = graph.Add("ShaderNodeAmbientOcclusion") iferr_return;
	graph.SetProperty(ao, "inside", inside);
	graph.SetProperty(ao, "only_local", local);
	graph.SetInput(ao, "Distance", distance);
	return NodeOutput { ao, "AO"_s };
}

maxon::Result<OctaneValue> OctaneShaders::DirtTexture(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// Measured on a cube of 100 cm on a floor (probe_dirt.py): 1 where nothing is near, darker towards a crease; its radius in document
	// units (radii of 10, 50 and 100 reach 5, 40 and 90 cm from the cube's foot; a radius of 1 in a metre document as 100 in a centimetre
	// one); the strength an exponent (0.5, 2 and 4 give the value at 1 to that power, within 0.03); "Invert normal" darkens the convex
	// edges instead (rays into the object), "Self" only by the object itself (the floor stays white beside the cube). Blender's Ambient
	// Occlusion (Inside, Only Local) as DIRT_EXPONENT says, to the power of the strength: a look-alike, Blender's rays are not Octane's.
	const maxon::String channel(walk.channel);
	NotTranslated(FormatString("a Dirt texture in @ is translated as a look-alike: Blender's Ambient Occlusion within its radius.", channel));
	if (_exporter.IsEevee())
		NotTranslated(FormatString("Eevee's Ambient Occlusion, which a Dirt texture in @ becomes, sees only what is on the screen (a floor beside a wall seen from "
			"above hardly darkens); Cycles traces it.", channel));
	const maxon::Float64 radius = maxon::Max(1e-6, GetFloatParameter(shader, DIRT_RADIUS, 1.0));
	const maxon::Float64 strength = maxon::Max(0.0, GetFloatParameter(shader, DIRT_STRENGTH, 1.0));
	const maxon::Int32 include = GetIntParameter(shader, DIRT_INCLUDE, 0);
	if (GetShaderParameter(shader, DIRT_RADIUS_LINK, _exporter.GetDocument()))
		NotTranslated(FormatString("the radius map of a Dirt texture in @ is not translated; its radius is used.", channel));
	if (include == 2)
		NotTranslated(FormatString("a Dirt texture in @ that sees only other objects is not translated; it sees all.", channel));
	if (GetFloatParameter(shader, DIRT_SPREAD, 1.0) != 1.0 || GetFloatParameter(shader, DIRT_DISTRIBUTION, 1.0) != 1.0 || GetFloatParameter(shader, DIRT_DETAILS, 0.0) != 0.0 ||
		GetFloatParameter(shader, DIRT_TOLERANCE, 0.0) != 0.0 || GetVectorParameter(shader, DIRT_BIAS, cinema::Vector(0.0, 0.0, 1.0)) != cinema::Vector(0.0, 0.0, 1.0))
	{
		NotTranslated(FormatString("the spread, distribution, details, tolerance and bias of a Dirt texture in @ are not translated (Blender samples the whole "
			"hemisphere).", channel));
	}
	const maxon::Float64 distance = Coords::FromDocument(_exporter.GetDocument()).Length(radius);
	const maxon::Bool inside = GetBoolParameter(shader, DIRT_INVERT_NORMAL, false);
	const NodeOutput far = Occlusion(_graph, distance, inside, include == 1) iferr_return;
	const NodeOutput near = Occlusion(_graph, distance * 0.5, inside, include == 1) iferr_return;
	const OctaneValue sum = ScalarMath("ADD", OctaneValue::Of(far), OctaneValue::Of(near)) iferr_return;
	const OctaneValue mean = ScalarMath("MULTIPLY", sum, OctaneValue::Of(0.5)) iferr_return;
	return ScalarMath("POWER", mean, OctaneValue::Of(DIRT_EXPONENT * strength));
}

maxon::Result<OctaneValue> OctaneShaders::CurvatureTexture(cinema::BaseShader* shader, const Walk& walk)
{
	iferr_scope;
	// Measured on the same cube (probe_dirt.py): "Convexity" (the default) bright along the cube's top edges (0.285 two centimetres in) and
	// faint inside its top (0.105 at its middle), "Concavity" along its foot on the floor (0.09 four centimetres away, nothing at 30), "All"
	// both; the radius in document units (1: nothing seen, 10: a thin line, 100 the default, 1000: everything); the strength as
	// 1 - exp(-strength^2 x). A look-alike from Blender's Ambient Occlusion (CURVATURE_REACH): bright edges, dark faces, not Octane's
	// profile. Offset, tolerance and "Invert normal" changed nothing measured.
	const maxon::String channel(walk.channel);
	NotTranslated(FormatString("a Curvature texture in @ is translated as a look-alike: Blender's Ambient Occlusion inside and outside the surface.", channel));
	if (_exporter.IsEevee())
		NotTranslated(FormatString("Eevee's Ambient Occlusion, which a Curvature texture in @ becomes, sees only what is on the screen; Cycles traces it.", channel));
	const maxon::Int32 mode = GetIntParameter(shader, CURVATURE_MODE, 2);
	const maxon::Float64 radius = maxon::Max(1e-6, GetFloatParameter(shader, CURVATURE_RADIUS, 100.0));
	const maxon::Float64 strength = maxon::Max(0.0, GetFloatParameter(shader, CURVATURE_STRENGTH, 1.0));
	const maxon::Int32 include = GetIntParameter(shader, CURVATURE_INCLUDE, 0);
	if (GetShaderParameter(shader, CURVATURE_RADIUS_LINK, _exporter.GetDocument()))
		NotTranslated(FormatString("the radius map of a Curvature texture in @ is not translated; its radius is used.", channel));
	if (include == 2)
		NotTranslated(FormatString("a Curvature texture in @ that sees only other objects is not translated; it sees all.", channel));
	if (GetFloatParameter(shader, CURVATURE_SPREAD, 1.0) != 1.0)
		NotTranslated(FormatString("the spread of a Curvature texture in @ is not translated (0.5 already hides nearly all of it in Octane).", channel));
	const maxon::Float64 distance = Coords::FromDocument(_exporter.GetDocument()).Length(radius * CURVATURE_REACH);
	OctaneValue sum = OctaneValue::Of(0.0);
	if (mode != 1)
	{
		const NodeOutput ao = Occlusion(_graph, distance, true, include == 1) iferr_return;
		const NodeOutput far = Occlusion(_graph, distance / CURVATURE_REACH, true, include == 1) iferr_return;
		const OctaneValue near = ScalarMath("MULTIPLY_ADD", OctaneValue::Of(ao), OctaneValue::Of(-CURVATURE_CONVEX), OctaneValue::Of(CURVATURE_CONVEX)) iferr_return;
		const OctaneValue whole = ScalarMath("MULTIPLY_ADD", OctaneValue::Of(far), OctaneValue::Of(-CURVATURE_CONVEX_FAR), OctaneValue::Of(CURVATURE_CONVEX_FAR)) iferr_return;
		sum = ScalarMath("ADD", near, whole) iferr_return;
	}
	if (mode == 1 || mode == 3)
	{
		const NodeOutput ao = Occlusion(_graph, distance, false, include == 1) iferr_return;
		const OctaneValue concave = ScalarMath("MULTIPLY_ADD", OctaneValue::Of(ao), OctaneValue::Of(-CURVATURE_CONCAVE), OctaneValue::Of(CURVATURE_CONCAVE)) iferr_return;
		sum = ScalarMath("ADD", sum, concave) iferr_return;
	}
	const OctaneValue scaled = ScalarMath("MULTIPLY", sum, OctaneValue::Of(-strength * strength)) iferr_return;
	const maxon::Int exponent = _graph.Add("ShaderNodeMath") iferr_return;
	_graph.SetProperty(exponent, "operation", "EXPONENT"_s);
	_graph.Link(scaled.out, exponent, "Value") iferr_return;
	return ScalarMath("SUBTRACT", OctaneValue::Of(1.0), OctaneValue::Of(NodeOutput { exponent, "Value"_s }));
}

maxon::Result<OctaneValue> OctaneShaders::WCoordinate()
{
	iferr_scope;
	// The W of the UVW: 0 on a mesh (measured on a plane); along a hair from its root, Blender's Hair Info Intercept [untested on hair].
	const maxon::Int info = _graph.Add("ShaderNodeHairInfo") iferr_return;
	return OctaneValue::Of(NodeOutput { info, "Intercept"_s });
}

maxon::Result<OctaneValue> OctaneShaders::PolygonSide(cinema::BaseShader* shader)
{
	iferr_scope;
	// Measured on a plane seen from both sides: 1 on a polygon's front (the side its normal points to, where a one-sided emission shines),
	// 0 on its back; "Invert" the other way round. 1 - Blender's Backfacing.
	const maxon::Int geometry = _graph.Add("ShaderNodeNewGeometry") iferr_return;
	const OctaneValue back = OctaneValue::Of(NodeOutput { geometry, "Backfacing"_s });
	if (GetBoolParameter(shader, POLYGON_SIDE_INVERT, false))
		return back;
	return ScalarMath("SUBTRACT", OctaneValue::Of(1.0), back);
}

} // namespace cyclesrender
