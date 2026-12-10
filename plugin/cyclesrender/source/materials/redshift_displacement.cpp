// SPDX-License-Identifier: Apache-2.0
// Redshift's Displacement node at the Output's Displacement (RedshiftNodes::Displacement, redshift_nodes.h; 0.4.0, N3a) as
// Blender's Displacement node. Before, it was named and the surface stayed flat.
//
// Measured on Redshift 2027.0.0's own render (internal/n2/probe_rs_displace.py: a plane of 100 cm, 50 x 50 polygons, seen
// nearly edge on, how far its band is lifted; docs/reference/c4d-sdk.md, "Redshift's Displacement node"):
//   - a height field (Map Encoding 2, the default) moves the surface along its normal by
//       Scale x (New Min + (value - Old Min) / (Old Max - Old Min) x (New Max - New Min)), not held to the new range,
//     in document units, the object's scale applied; the value is the mean of the texture's red, green and blue as the
//     Texture node gives them (a grey of 0.5 read as RAW 5.02 of 10, as sRGB 2.1; pure red, green or blue a third each);
//   - it displaces without a Redshift Object tag (as with the tag's mode "Render Settings" or "On"); the tag counts only
//     with its geometry override: mode "Off" then switches the displacement off, "Displacement Scale" is a factor, and with
//     "Auto" off the "Maximum Displacement" holds the distance; "Displacement" off in Redshift's render settings switches it
//     off for every object, whatever its tag says;
//   - it moves the points the mesh has (a step across one polygon lifts the whole polygon by the mean), unless the tag
//     tessellates; the type (tessellation-free or vertex) changes nothing in that.
// What is per object travels as two object properties (OBJECT_RS_DISPLACEMENT, OBJECT_RS_DISPLACEMENT_MAX, material_export.h),
// so one material serves objects with different tags. The vector encodings (0 and 1) are named and not translated.

#include "c4d.h"
#include "maxon/graph_basics.h"
#include "maxon/nodesgraph.h"

#include "../scene/coords.h"
#include "material_export.h"
#include "redshift_nodes.h"

namespace cyclesrender
{

maxon::Result<NodeOutput> RedshiftNodes::Displacement(const maxon::GraphNode& rs)
{
	iferr_scope;
	const maxon::Char* const what = "Displacement";
	const maxon::Float64 encoding = Value(rs, "map_encoding", 2.0) iferr_return;
	if (encoding != 2.0)
	{
		Warn("the Displacement node at its Output displaces by a vector map (its Map Encoding), which is not translated; the surface is not displaced."_s);
		return NodeOutput();
	}
	const maxon::GraphNode port = Port(rs, "texmap") iferr_return;
	const maxon::Bool wired = IsWired(port) iferr_return;
	if (!wired)
		return NodeOutput();
	const NodeOutput texture = Wired(port, false, what) iferr_return;
	if (!texture.IsValid())
	{
		Warn("what is wired into the Displacement node at its Output is not translated; the surface is not displaced."_s);
		return NodeOutput();
	}
	// The height: the mean of the three channels, from the old range into the new one.
	Term height = VMath("DOT_PRODUCT", Term::Of(texture), Term::Of(cinema::Vector(1.0 / 3.0))) iferr_return;
	const maxon::Float64 oldMin = Setting(rs, "oldrange_min", 0.0, what, "") iferr_return;
	const maxon::Float64 oldMax = Setting(rs, "oldrange_max", 1.0, what, "") iferr_return;
	const maxon::Float64 newMin = Setting(rs, "newrange_min", 0.0, what, "") iferr_return;
	const maxon::Float64 newMax = Setting(rs, "newrange_max", 1.0, what, "") iferr_return;
	const maxon::Float64 scale = Setting(rs, "scale", 1.0, what, "") iferr_return;
	if (scale < 0.0)
		Warn("the Displacement node at its Output has a negative Scale: the surface moves inwards by the full distance, where Redshift moves it less far."_s);
	const maxon::Float64 oldWidth = maxon::Abs(oldMax - oldMin) > 1e-9 ? oldMax - oldMin : 1.0;
	const maxon::Float64 slope = (newMax - newMin) / oldWidth;
	// In document units: times the node's scale and the object's factor (its tag's scale; 0 where its tag or the render
	// settings switch the displacement off), held to the object's maximum.
	height = Math("MULTIPLY_ADD", height, Term::Number(slope * scale), Term::Number((newMin - oldMin * slope) * scale)) iferr_return;
	_exporter.UseAttribute(maxon::String(OBJECT_RS_DISPLACEMENT));
	_exporter.UseAttribute(maxon::String(OBJECT_RS_DISPLACEMENT_MAX));
	const Term factor = AttributeTerm(maxon::String(OBJECT_RS_DISPLACEMENT), "Fac", false) iferr_return;
	const Term most = AttributeTerm(maxon::String(OBJECT_RS_DISPLACEMENT_MAX), "Fac", false) iferr_return;
	height = Math("MULTIPLY", height, factor) iferr_return;
	height = Math("MINIMUM", height, most) iferr_return;
	const Term least = Math("MULTIPLY", most, Term::Number(-1.0)) iferr_return;
	height = Math("MAXIMUM", height, least) iferr_return;

	const maxon::Int node = _graph.Add("ShaderNodeDisplacement") iferr_return;
	_graph.SetProperty(node, "space", "OBJECT"_s);
	Set(node, "Height", height, true) iferr_return;
	_graph.SetInput(node, "Midlevel", 0.0);
	_graph.SetInput(node, "Scale", Coords::FromDocument(_exporter.GetDocument()).GetScale());
	return NodeOutput { node, "Displacement"_s };
}

} // namespace cyclesrender
