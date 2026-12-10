// SPDX-License-Identifier: Apache-2.0
// OctaneRender's environments (octane_environment.h): which document is set up for Octane, the Environment tag's roles, and its
// world as Blender nodes. Reading order: the document, the tag's roles, then the world (the direction's place in the picture,
// the texture through the Octane shader walker, the power).

#include "c4d.h"
#include "customgui_inexclude.h"

#include "../sdk_compat.h"
#include "../materials/octane_nodes.h"
#include "octane_environment.h"
#include "octane_ids.h"
#include "parameters.h"

namespace cyclesrender
{

const cinema::BaseVideoPost* FindOctaneRenderer(const cinema::BaseDocument* doc)
{
	const cinema::RenderData* const renderData = doc ? doc->GetActiveRenderData() : nullptr;
	for (const cinema::BaseVideoPost* post = renderData ? FirstVideoPost(renderData) : nullptr; post; post = post->GetNext())
	{
		if (post->GetType() == OCTANE_RENDERER)
			return post;
	}
	return nullptr;
}

maxon::Bool IsSetUpForOctane(const cinema::BaseDocument* doc)
{
	if (!doc)
		return false;
	if (FindOctaneRenderer(doc))
		return true;
	const cinema::BaseContainer* const data = doc->GetDataInstance();
	const cinema::BaseContainer* const settings = data ? data->GetContainerInstance(OCTANE_DOCUMENT_SETTINGS) : nullptr;
	return settings && settings->GetIndexId(0) != NOTOK;
}

const cinema::BaseTag* FindOctaneEnvironmentTag(const cinema::BaseObject* sky)
{
	if (!sky || sky->GetType() != Osky)
		return nullptr;
	for (const cinema::BaseTag* tag = sky->GetFirstTag(); tag; tag = tag->GetNext())
	{
		if (tag->GetType() == OCTANE_ENVIRONMENT_TAG)
			return tag;
	}
	return nullptr;
}

const cinema::BaseTag* FindOctaneDaylight(const cinema::BaseObject* light)
{
	if (!light || light->GetType() != Olight)
		return nullptr;
	for (const cinema::BaseTag* tag = light->GetFirstTag(); tag; tag = tag->GetNext())
	{
		if (tag->GetType() == OCTANE_DAYLIGHT_TAG)
			return tag;
	}
	return nullptr;
}

// The slot of an Octane environment (an Environment tag's or a Daylight tag's, which keep it under other ids): primary or visible,
// and what sees a visible one.
struct OctaneSlot
{
	maxon::Bool found = false;			// the object is an Octane environment at all
	maxon::Bool visible = false;		// a visible environment (else the primary one)
	maxon::Bool backplate = false;	// the camera sees a visible environment
	maxon::Bool reflect = false;		// reflections see it
	maxon::Bool refract = false;		// refractions see it
};

// The slot of @p source: a Sky's Environment tag, else a light's Daylight tag (which counts only while its type is the first of its
// menu, the daylight environment); not found for anything else.
static OctaneSlot ReadSlot(const cinema::BaseObject* source)
{
	OctaneSlot slot;
	if (const cinema::BaseTag* const tag = FindOctaneEnvironmentTag(source))
	{
		slot.found = true;
		slot.visible = GetIntParameter(tag, ENVTAG_SLOT, ENVTAG_SLOT_PRIMARY) == ENVTAG_SLOT_VISIBLE;
		slot.backplate = GetBoolParameter(tag, ENVTAG_VIS_BACKPLATE, true);
		slot.reflect = GetBoolParameter(tag, ENVTAG_VIS_REFLECT, false);
		slot.refract = GetBoolParameter(tag, ENVTAG_VIS_REFRACT, false);
	}
	else if (const cinema::BaseTag* const daylight = FindOctaneDaylight(source))
	{
		slot.found = GetIntParameter(daylight, DAYLIGHT_ENV_TYPE, 0) == 0;
		slot.visible = GetIntParameter(daylight, DAYLIGHT_SLOT, ENVTAG_SLOT_PRIMARY) == ENVTAG_SLOT_VISIBLE;
		slot.backplate = GetBoolParameter(daylight, DAYLIGHT_VIS_BACKPLATE, true);
		slot.reflect = GetBoolParameter(daylight, DAYLIGHT_VIS_REFLECT, false);
		slot.refract = GetBoolParameter(daylight, DAYLIGHT_VIS_REFRACT, false);
	}
	return slot;
}

EnvironmentRoles GetOctaneEnvironmentRoles(const cinema::BaseObject* source)
{
	EnvironmentRoles roles;
	const OctaneSlot slot = ReadSlot(source);
	if (!slot.found)
		return roles;
	if (slot.visible)
	{
		roles.camera = slot.backplate;
		return roles;
	}
	roles.camera = true;
	roles.lighting = true;
	return roles;
}

maxon::Bool IsOctaneBackplate(const cinema::BaseObject* source)
{
	const OctaneSlot slot = ReadSlot(source);
	return slot.found && slot.visible && slot.backplate;
}

OctaneVisibleRays GetOctaneVisibleRays(const cinema::BaseObject* source)
{
	OctaneVisibleRays rays;
	const OctaneSlot slot = ReadSlot(source);
	if (slot.found && slot.visible)
	{
		rays.glossy = slot.reflect;
		rays.transmission = slot.refract;
	}
	return rays;
}

// The place in a spherical picture that the view direction looks up (octane_environment.h): Blender's world direction (the
// Texture Coordinate's Generated, normalized; Blender's axes are Cinema 4D's X, Z, Y), turned by the Sky's matrix as Octane turns
// it, then U = 0.5 + atan2(x, z) / 2 pi - RotX and V = 0.5 + asin(y) / pi - RotY in Cinema 4D's axes.
static maxon::Result<NodeOutput> AddSphericalLookup(NodeGraph& graph, const cinema::Matrix& mg, maxon::Float64 rotX, maxon::Float64 rotY)
{
	iferr_scope;
	const maxon::Int coordinates = graph.Add("ShaderNodeTexCoord") iferr_return;
	const maxon::Int normalize = graph.Add("ShaderNodeVectorMath") iferr_return;
	graph.SetProperty(normalize, "operation", "NORMALIZE"_s);
	graph.Link(NodeOutput { coordinates, "Generated"_s }, normalize, "Vector") iferr_return;
	const cinema::Vector v1 = mg.sqmat.v1.GetNormalized();
	const cinema::Vector v2 = mg.sqmat.v2.GetNormalized();
	const cinema::Vector v3 = mg.sqmat.v3.GetNormalized();
	// d = M c, with c = (g.x, g.z, g.y) the direction in Cinema 4D's axes: each component a dot product with g.
	const cinema::Vector rows[3] = { cinema::Vector(v1.x, v3.x, v2.x), cinema::Vector(v1.y, v3.y, v2.y), cinema::Vector(v1.z, v3.z, v2.z) };
	maxon::Int dots[3];
	for (maxon::Int i = 0; i < 3; ++i)
	{
		dots[i] = graph.Add("ShaderNodeVectorMath") iferr_return;
		graph.SetProperty(dots[i], "operation", "DOT_PRODUCT"_s);
		graph.Link(NodeOutput { normalize, "Vector"_s }, dots[i], "Vector") iferr_return;
		graph.SetInput(dots[i], "Vector_001", rows[i]);
	}
	const maxon::Int longitude = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(longitude, "operation", "ARCTAN2"_s);
	graph.Link(NodeOutput { dots[0], "Value"_s }, longitude, "Value") iferr_return;
	graph.Link(NodeOutput { dots[2], "Value"_s }, longitude, "Value_001") iferr_return;
	const maxon::Int u = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(u, "operation", "MULTIPLY_ADD"_s);
	graph.Link(NodeOutput { longitude, "Value"_s }, u, "Value") iferr_return;
	graph.SetInput(u, "Value_001", 0.5 / maxon::PI);
	graph.SetInput(u, "Value_002", 0.5 - rotX);
	const maxon::Int clamp = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(clamp, "operation", "MINIMUM"_s);
	graph.Link(NodeOutput { dots[1], "Value"_s }, clamp, "Value") iferr_return;
	graph.SetInput(clamp, "Value_001", 1.0);
	const maxon::Int latitude = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(latitude, "operation", "ARCSINE"_s);
	graph.Link(NodeOutput { clamp, "Value"_s }, latitude, "Value") iferr_return;
	const maxon::Int v = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(v, "operation", "MULTIPLY_ADD"_s);
	graph.Link(NodeOutput { latitude, "Value"_s }, v, "Value") iferr_return;
	graph.SetInput(v, "Value_001", 1.0 / maxon::PI);
	graph.SetInput(v, "Value_002", 0.5 - rotY);
	const maxon::Int combine = graph.Add("ShaderNodeCombineXYZ") iferr_return;
	graph.Link(NodeOutput { u, "Value"_s }, combine, "X") iferr_return;
	graph.Link(NodeOutput { v, "Value"_s }, combine, "Y") iferr_return;
	return NodeOutput { combine, "Vector"_s };
}

// What the tag holds that is not translated, named once.
static void NameEnvironmentLimits(MaterialExporter& materials, const cinema::BaseObject* sky, const cinema::BaseTag* tag)
{
	maxon::String left;
	const auto note = [&left](maxon::Bool differs, const maxon::Char* what)
	{
		if (differs)
			left += left.IsEmpty() ? maxon::String(what) : ", "_s + maxon::String(what);
	};
	cinema::BaseDocument* const doc = materials.GetDocument();
	note(GetShaderParameter(tag, ENVTAG_MEDIUM, doc) != nullptr, "its medium");
	note(GetShaderParameter(tag, ENVTAG_AO_TEXTURE, doc) != nullptr, "its AO texture");
	const cinema::GeData data = GetParameterData(tag, ENVTAG_EXCLUSION_LIST);
	const cinema::InExcludeData* const list = data.GetCustomDataType<cinema::InExcludeData>();
	note((list && list->GetObjectCount() > 0) || GetIntParameter(tag, ENVTAG_EXCLUSION_MODE, 1) == 0, "its include or exclude list (Blender's world lights every object)");
	if (left.IsPopulated())
		materials.Warn(FormatString("Environment \"@\": not translated of its Octane Environment tag: @.", sky->GetName(), left));
}

// Octane's Daylight tag's sky (0.4.0): Blender's Sky Texture (Multiple Scattering, whatever Octane's model), without its sun disc
// (the sun is the light's own item, scene/octane_light.h), the sun where the light shines from, times a colour fitted to the light
// Octane's sky (its "Octane daylight model" at power 1) throws on a horizontal plane with the sun 30 degrees high (the test
// octane_environment, "daylight": Octane's sky alone gives (0.046, 0.136, 0.298) on a plane of 0.5, Blender's at strength 1 (1.09,
// 1.87, 3.25)). Seen by the camera Blender's sky is then 0.8 of Octane's at the zenith and up to 1.6 times it at the horizon. A
// look-alike, named with what is left out.
static const cinema::Vector DAYLIGHT_SKY_TINT = cinema::Vector(0.0422, 0.0730, 0.0917);

static maxon::Result<NodeOutput> AddOctaneDaylightSky(MaterialExporter& materials, NodeGraph& graph, const cinema::BaseObject* light, const cinema::BaseTag* tag,
	const cinema::Matrix& mg)
{
	iferr_scope;
	const cinema::Vector shines = mg.sqmat.v3.GetLength() > 0.0 ? mg.sqmat.v3.GetNormalized() : cinema::Vector(0.0, -1.0, 0.0);
	const cinema::Vector sun = -shines;
	const maxon::Float64 elevation = maxon::ASin(maxon::ClampValue(sun.y, -1.0, 1.0));
	maxon::Float64 rotation = maxon::ATan2(sun.x, sun.z);
	if (rotation < 0.0)
		rotation += 2.0 * maxon::PI;
	const maxon::Int32 model = GetIntParameter(tag, DAYLIGHT_MODEL, DAYLIGHT_MODEL_OCTANE);
	const maxon::Int texture = graph.Add("ShaderNodeTexSky") iferr_return;
	graph.SetProperty(texture, "sky_type", "MULTIPLE_SCATTERING"_s);
	graph.SetPropertyJson(texture, "sun_disc", "false"_s);
	graph.SetPropertyJson(texture, "sun_elevation", maxon::String::FloatToString(elevation, -1, 9));
	graph.SetPropertyJson(texture, "sun_rotation", maxon::String::FloatToString(rotation, -1, 9));
	graph.SetPropertyJson(texture, "sun_direction", FormatString("[@, @, @]", maxon::String::FloatToString(sun.x, -1, 9), maxon::String::FloatToString(sun.z, -1, 9),
		maxon::String::FloatToString(sun.y, -1, 9)));
	const maxon::Int tint = graph.Add("ShaderNodeMix") iferr_return;
	graph.SetProperty(tint, "data_type", "RGBA"_s);
	graph.SetProperty(tint, "blend_type", "MULTIPLY"_s);
	graph.SetInput(tint, "Factor_Float", 1.0);
	graph.SetInput(tint, "B_Color", materials.GetColors().FromRec709(DAYLIGHT_SKY_TINT));
	graph.Link(NodeOutput { texture, "Color"_s }, tint, "A_Color") iferr_return;
	const maxon::Int background = graph.Add("ShaderNodeBackground") iferr_return;
	graph.SetInput(background, "Strength", maxon::Max(0.0, GetFloatParameter(tag, DAYLIGHT_POWER, 1.0)));
	graph.Link(NodeOutput { tint, "Result_Color"_s }, background, "Color") iferr_return;
	maxon::String left;
	const auto note = [&left](maxon::Bool differs, const maxon::Char* what)
	{
		if (differs)
			left += left.IsEmpty() ? maxon::String(what) : ", "_s + maxon::String(what);
	};
	note(model != DAYLIGHT_MODEL_OCTANE, "its daylight model (rendered as the Octane model's look-alike)");
	note(GetFloatParameter(tag, DAYLIGHT_TURBIDITY, 2.2) != 2.2, "its turbidity");
	note(GetVectorParameter(tag, DAYLIGHT_SKY_COLOR, cinema::Vector(0.05, 0.3, 1.0)) != cinema::Vector(0.05, 0.3, 1.0), "its sky colour");
	note(GetVectorParameter(tag, DAYLIGHT_SUN_COLOR, cinema::Vector(0.6, 0.12, 0.02)) != cinema::Vector(0.6, 0.12, 0.02), "its sun colour");
	note(GetFloatParameter(tag, DAYLIGHT_NORTH, 0.0) != 0.0, "its north offset");
	note(GetVectorParameter(tag, DAYLIGHT_GROUND_COLOR, cinema::Vector(0.0)) != cinema::Vector(0.0), "its ground colour");
	note(GetShaderParameter(tag, DAYLIGHT_MEDIUM, materials.GetDocument()) != nullptr, "its medium");
	materials.Warn(FormatString("Light \"@\": Octane's Daylight is rendered as Blender's Sky Texture and a sun light, fitted to Octane's sky with the sun 30 degrees "
		"high; a look-alike (docs/reference/c4d-sdk.md, \"Octane\").", light->GetName()));
	if (left.IsPopulated())
		materials.Warn(FormatString("Light \"@\": not translated of its Octane Daylight tag: @.", light->GetName(), left));
	return NodeOutput { background, "Background"_s };
}

maxon::Result<NodeOutput> AddOctaneEnvironment(MaterialExporter& materials, NodeGraph& graph, const cinema::BaseObject* sky, const cinema::Matrix& mg)
{
	iferr_scope;
	if (const cinema::BaseTag* const daylight = FindOctaneDaylight(sky))
		return AddOctaneDaylightSky(materials, graph, sky, daylight, mg);
	const cinema::BaseTag* const tag = FindOctaneEnvironmentTag(sky);
	const maxon::Int background = graph.Add("ShaderNodeBackground") iferr_return;
	if (!tag)
	{
		graph.SetInput(background, "Strength", 0.0);
		return NodeOutput { background, "Background"_s };
	}
	NameEnvironmentLimits(materials, sky, tag);
	const maxon::Float64 power = maxon::Max(0.0, GetFloatParameter(tag, ENVTAG_POWER, 1.0));
	graph.SetInput(background, "Strength", power);
	cinema::BaseShader* const texture = GetShaderParameter(tag, ENVTAG_TEXTURE, materials.GetDocument());
	if (!texture)
	{
		// Measured: a tag without a texture renders black.
		graph.SetInput(background, "Color", cinema::Vector(0.0));
		return NodeOutput { background, "Background"_s };
	}
	OctaneShaders shaders(materials, graph, FormatString("Environment \"@\"", sky->GetName()), sky->GetName());
	const NodeOutput lookup = AddSphericalLookup(graph, mg, GetFloatParameter(tag, ENVTAG_ROTX, 0.0), GetFloatParameter(tag, ENVTAG_ROTY, 0.0)) iferr_return;
	const OctaneValue value = shaders.EvaluateAt(texture, lookup, "its texture") iferr_return;
	if (!value.valid)
	{
		// Named by the walker; Octane's own empty texture is black.
		graph.SetInput(background, "Color", cinema::Vector(0.0));
		return NodeOutput { background, "Background"_s };
	}
	if (value.IsConstant())
	{
		graph.SetInput(background, "Color", shaders.Color(value.value));
	}
	else
	{
		const NodeOutput color = shaders.ToRenderSpace(value.out) iferr_return;
		graph.Link(color, background, "Color") iferr_return;
	}
	return NodeOutput { background, "Background"_s };
}

} // namespace cyclesrender
