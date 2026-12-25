// SPDX-License-Identifier: Apache-2.0
// The `world` item: a Sky object's panorama, a Redshift dome light, the Cycles Environment object, or
// the plain default world of the Render Settings; what the camera sees and what lights the scene may
// come from two of them, joined by a Light Path node (environment_export.h).
//
// Reading order: the parts each add their nodes to one graph and hand back their Background's output: plain colours and
// panoramas (AddBackground, AddPanorama), a Sky (AddSkyObject), Redshift's domes and Sun & Sky (AddDomeLook to
// DomeVisibility, AddDomeWorld), the Background object, the Cycles Environment (AddEnvironment), the two fogs;
// ExportWorldItem joins them.

#include "c4d.h"
#include "maxon/url.h"
#include "drsfile.h"
#include "mmaterial.h"
#include "oenvironment.h"
#include "orslight.h"
#include "ttexture.h"
#include "xbitmap.h"

#include "ocyclesenvironment.h"

#include "../ids.h"
#include "../sdk_compat.h"
#include "../materials/cycles_node_material.h"
#include "../materials/image_files.h"
#include "coords.h"
#include "environment_export.h"
#include "environment_lights.h"
#include "light_export.h"
#include "cycles4d_lights.h"
#include "octane_environment.h"
#include "parameters.h"
#include "redshift_ids.h"
#include "redshift_sky.h"
#include "../session/blender_install.h"
#include "../session/json_writer.h"

namespace cyclesrender
{

// Euler angles (X, then Y, then Z: Blender's default order) of a rotation given by its
// columns x, y, z.
static cinema::Vector EulerXYZ(const cinema::Vector& x, const cinema::Vector& y, const cinema::Vector& z)
{
	// Row 2 of the matrix is (x.z, y.z, z.z) = (-sin b, sin a cos b, cos a cos b).
	const maxon::Float64 sinB = maxon::ClampValue(-x.z, -1.0, 1.0);
	const maxon::Float64 b = maxon::ASin(sinB);
	if (maxon::Abs(sinB) > 0.999999)
	{
		// Looking straight along the pole: only the sum of the other two angles is defined.
		return cinema::Vector(maxon::ATan2(-z.y, y.y), b, 0.0);
	}
	return cinema::Vector(maxon::ATan2(y.z, z.z), b, maxon::ATan2(x.y, x.x));
}

static void NoteImage(maxon::String& images, const maxon::String& image)
{
	if (image.IsEmpty())
		return;
	images += images.IsEmpty() ? image : ";"_s + image;
}

// A plain colour.
static maxon::Result<NodeOutput> AddBackground(NodeGraph& graph, const cinema::Vector& color, maxon::Float64 strength)
{
	iferr_scope;
	const maxon::Int background = graph.Add("ShaderNodeBackground") iferr_return;
	graph.SetInput(background, "Color", color);
	graph.SetInput(background, "Strength", strength);
	return NodeOutput { background, "Background"_s };
}

// The first Blender whose Eevee tells a diffuse ray from a reflection in the world (measured: 5.0 does not, 5.1 to 5.3 do).
static const maxon::Int32 EEVEE_WORLD_RAYS_VERSION = 501;

// The sun's angular diameter: Redshift's disc and the softness of its suns were not measured.
static const maxon::Float64 SUN_DIAMETER = 0.53 * maxon::PI / 180.0;

// A panorama image's colour, turned with the object that carries it.
// @param[in] asBlender      False for a Sky object's panorama (mirrored in X against Blender's); true for a map that runs as
//                           Blender's does (a Redshift dome without Flip Horizontal).
// @param[in] projection     The Environment Texture's projection (Blender's identifier).
// @param[in] interpolation  Its interpolation, or empty for Blender's default.
static maxon::Result<NodeOutput> AddPanoramaColor(NodeGraph& graph, const maxon::String& image, const cinema::Matrix& skyMg, maxon::Bool asBlender,
	const maxon::String& projection, const maxon::String& interpolation)
{
	iferr_scope;

	// A panorama. Seen from inside an unrotated Sky object, Cinema 4D puts the image's left edge
	// towards +X and its quarter point towards +Z, continuing towards -X. Blender puts the image
	// centre towards its +X and continues towards -Y. In Blender's axes the two differ by a mirror
	// of X, which the Mapping node applies as a scale of -1.
	//
	// With R the Sky object's rotation in Blender's axes and K that mirror, a view direction d
	// must look up the image at K * R^-1 * d. The Mapping node computes Rotation * Scale * d with
	// Scale = K, so Rotation = K * R^-1 * K.
	const cinema::Vector rx = cinema::Vector(skyMg.sqmat.v1.x, skyMg.sqmat.v1.z, skyMg.sqmat.v1.y).GetNormalized();
	const cinema::Vector ry = cinema::Vector(skyMg.sqmat.v3.x, skyMg.sqmat.v3.z, skyMg.sqmat.v3.y).GetNormalized();
	const cinema::Vector rz = cinema::Vector(skyMg.sqmat.v2.x, skyMg.sqmat.v2.z, skyMg.sqmat.v2.y).GetNormalized();
	// Columns of R^-1 are the rows of R; K negates the first row and the first column.
	// (Without the mirror, for a Redshift dome map, K is the identity and Rotation = R^-1.)
	const maxon::Float64 k = asBlender ? 1.0 : -1.0;
	const cinema::Vector column0(rx.x, k * ry.x, k * rz.x);
	const cinema::Vector column1(k * rx.y, ry.y, rz.y);
	const cinema::Vector column2(k * rx.z, ry.z, rz.z);
	const cinema::Vector rotation = EulerXYZ(column0, column1, column2);

	const maxon::Int coordinates = graph.Add("ShaderNodeTexCoord") iferr_return;
	const maxon::Int mapping = graph.Add("ShaderNodeMapping") iferr_return;
	const maxon::Int environment = graph.Add("ShaderNodeTexEnvironment") iferr_return;
	graph.SetProperty(mapping, "vector_type", "POINT"_s);
	graph.SetInput(mapping, "Scale", cinema::Vector(asBlender ? 1.0 : -1.0, 1.0, 1.0));
	graph.SetInput(mapping, "Rotation", rotation);
	graph.SetProperty(environment, "image", image);
	graph.SetProperty(environment, "projection", projection);
	if (interpolation.IsPopulated())
		graph.SetProperty(environment, "interpolation", interpolation);
	graph.Link(NodeOutput { coordinates, "Generated"_s }, mapping, "Vector") iferr_return;
	graph.Link(NodeOutput { mapping, "Vector"_s }, environment, "Vector") iferr_return;
	return NodeOutput { environment, "Color"_s };
}

// A Sky object's or a Cycles Environment's panorama image as a Background, turned with that object (AddPanoramaColor).
// @param[in] strength       Multiplies the image.
static maxon::Result<NodeOutput> AddPanorama(NodeGraph& graph, const maxon::String& image, const cinema::Matrix& skyMg, maxon::Float64 strength,
	const maxon::String& projection = "EQUIRECTANGULAR"_s, const maxon::String& interpolation = maxon::String())
{
	iferr_scope;
	const NodeOutput picture = AddPanoramaColor(graph, image, skyMg, false, projection, interpolation) iferr_return;
	const maxon::Int background = graph.Add("ShaderNodeBackground") iferr_return;
	graph.SetInput(background, "Strength", strength);
	graph.Link(picture, background, "Color") iferr_return;
	return NodeOutput { background, "Background"_s };
}

// A Sky object: its material's luminance channel, or its colour channel when luminance is off.
static maxon::Result<NodeOutput> AddSkyObject(MaterialExporter& materials, NodeGraph& graph, const cinema::BaseObject* sky, const cinema::Matrix& skyMg,
	cinema::BaseMaterial* skyMaterial, maxon::String& images)
{
	iferr_scope;

	SceneWriter& writer = materials.GetWriter();
	const DocumentColors& colors = materials.GetColors();
	if (!skyMaterial || skyMaterial->GetType() != Mmaterial)
	{
		// Cinema 4D renders a Sky without a material as plain white.
		if (skyMaterial)
			writer.Warn(FormatString("Sky \"@\": only classic materials are translated for the sky so far; a white sky is used.", sky->GetName()));
		return AddBackground(graph, cinema::Vector(1.0), 1.0);
	}
	const maxon::Bool luminance = GetBoolParameter(skyMaterial, MATERIAL_USE_LUMINANCE, false);
	const cinema::Vector color = colors.Input(luminance
		? GetVectorParameter(skyMaterial, MATERIAL_LUMINANCE_COLOR, cinema::Vector(1.0)) * GetFloatParameter(skyMaterial, MATERIAL_LUMINANCE_BRIGHTNESS, 1.0)
		: GetVectorParameter(skyMaterial, MATERIAL_COLOR_COLOR, cinema::Vector(1.0)) * GetFloatParameter(skyMaterial, MATERIAL_COLOR_BRIGHTNESS, 1.0));
	cinema::BaseShader* const shader = GetShaderParameter(skyMaterial, luminance ? MATERIAL_LUMINANCE_SHADER : MATERIAL_COLOR_SHADER, materials.GetDocument());

	maxon::String image = materials.GetImageId(shader, true) iferr_return;
	if (image.IsEmpty() && shader && shader->GetType() == Xbitmap && GetFilenameParameter(shader, BITMAPSHADER_FILENAME).IsPopulated())
	{
		// A file Blender cannot load as the document's colour settings read it (a linear
		// panorama without Linear Workflow): baked, the picture holds what Cinema 4D uses.
		image = materials.GetBakedImageId(shader) iferr_return;
	}
	if (image.IsEmpty())
	{
		if (shader)
			writer.Warn(FormatString("Sky \"@\": the @ shader is not translated yet; the sky uses the channel's plain colour.", sky->GetName(), shader->GetTypeName()));
		return AddBackground(graph, color, 1.0);
	}
	NoteImage(images, image);
	return AddPanorama(graph, image, skyMg, 1.0);
}

// The path of a dome light's map (a URL), or empty. The texture is a parameter of Redshift's own file type
// (REDSHIFT_FILE_TYPE), and the path one of its parts: both levels of the id must name their type, or nothing comes back.
static maxon::String DomeMapPath(const cinema::BaseObject* dome)
{
	cinema::GeData data;
	if (dome->GetParameter(CreateDescID(cinema::DescLevel(REDSHIFT_LIGHT_DOME_TEX0, REDSHIFT_FILE_TYPE, 0), cinema::DescLevel(REDSHIFT_FILE_PATH, cinema::DTYPE_STRING, 0)),
		data, cinema::DESCFLAGS_GET::NONE) && data.GetType() == cinema::DA_STRING)
	{
		return data.GetString();
	}
	return maxon::String();
}

// Whether the dome's world varies (a map, or a Redshift Sun & Sky), which Cycles then samples as a light.
static maxon::Bool DomeHasMap(const cinema::BaseObject* dome)
{
	return dome->GetType() == Orssky || DomeMapPath(dome).IsPopulated();
}

// What one dome shows, before its contributions: its map's colour (a node's output) or its plain colour, and a strength.
struct DomeLook
{
	NodeOutput color;                 ///< the map's colour; not valid for a dome without a map
	cinema::Vector constant;          ///< the plain colour of a dome without a map
	maxon::Float64 strength = 1.0;
	maxon::Float64 cameraScale = 1.0;   ///< for the camera the strength times this (a Redshift Sun & Sky's cameraFactor)
};

// The sun of a Redshift Sun & Sky in degrees above the horizon, and where it stands (Cinema 4D's world axes).
static maxon::Float64 SkySunElevation(const cinema::BaseObject* sky, const cinema::Matrix& mg, const cinema::BaseDocument* doc, cinema::Vector& sun)
{
	maxon::Bool linked = false;
	sun = GetRedshiftSkySunDirection(sky, mg, doc, linked);
	return maxon::ASin(maxon::ClampValue(sun.y, -1.0, 1.0)) * 180.0 / maxon::PI;
}

// A Redshift Sun & Sky (0.3.0): Blender's Sky Texture of the model fitted to Redshift's, without its sun disc,
// times the fitted factor and colour and the sky's Intensity Multiplier (redshift_sky.h); its sun is a light of its own
// (AddSkySun).
static maxon::Result<DomeLook> AddRedshiftSkyLook(MaterialExporter& materials, NodeGraph& graph, const cinema::BaseObject* sky, const cinema::Matrix& mg)
{
	iferr_scope;
	cinema::Vector sun;
	const maxon::Float64 elevation = SkySunElevation(sky, mg, materials.GetDocument(), sun);
	const RedshiftSkyFit fit = GetRedshiftSkyFit(GetIntParameter(sky, REDSHIFT_SKY_MODEL, 2), elevation);
	const maxon::Int texture = graph.Add("ShaderNodeTexSky") iferr_return;
	graph.SetProperty(texture, "sky_type", maxon::String(fit.blenderModel));
	graph.SetPropertyJson(texture, "sun_disc", "false"_s);
	maxon::Float64 rotation = maxon::ATan2(sun.x, sun.z);
	if (rotation < 0.0)
		rotation += 2.0 * maxon::PI;
	graph.SetPropertyJson(texture, "sun_elevation", maxon::String::FloatToString(elevation * maxon::PI / 180.0, -1, 9));
	graph.SetPropertyJson(texture, "sun_rotation", maxon::String::FloatToString(rotation, -1, 9));
	graph.SetPropertyJson(texture, "sun_direction", FormatString("[@, @, @]", maxon::String::FloatToString(sun.x, -1, 9), maxon::String::FloatToString(sun.z, -1, 9),
		maxon::String::FloatToString(sun.y, -1, 9)));
	const maxon::Int mix = graph.Add("ShaderNodeMix") iferr_return;
	graph.SetProperty(mix, "data_type", "RGBA"_s);
	graph.SetProperty(mix, "blend_type", "MULTIPLY"_s);
	graph.SetInput(mix, "Factor_Float", 1.0);
	graph.SetInput(mix, "B_Color", RedshiftSkyColor(materials.GetColors(), fit.skyTint));
	graph.Link(NodeOutput { texture, "Color"_s }, mix, "A_Color") iferr_return;
	DomeLook look;
	look.color = NodeOutput { mix, "Result_Color"_s };
	look.strength = fit.skyFactor * maxon::Max(0.0, GetFloatParameter(sky, REDSHIFT_SKY_MULTIPLIER, 1.0));
	look.cameraScale = fit.cameraFactor;
	return look;
}

// The sun of a Redshift Sun & Sky that lights the scene: a sun light of Redshift's measured irradiance and colour (a
// Physical Sun linked to the sky lights nothing by itself, measured: the sky renders it), shining from where the sun
// stands, times the sky's Intensity Multiplier, seen by the rays the sky's contributions let see it. Blender's own sun
// disc is left out (Eevee has none): the light serves both engines alike.
// @param[in] multiplier     The "Light Multiplier" render setting, which counts for the sun as for a Physical Sun of no sky.
static void AddSkySun(MaterialExporter& materials, const cinema::BaseObject* sky, const cinema::Matrix& mg, const DomeContributions& contributions, maxon::Int index,
	maxon::Float64 multiplier)
{
	cinema::Vector sun;
	const maxon::Float64 elevation = SkySunElevation(sky, mg, materials.GetDocument(), sun);
	const RedshiftSkyFit fit = GetRedshiftSkyFit(GetIntParameter(sky, REDSHIFT_SKY_MODEL, 2), elevation);
	const cinema::Vector irradiance = RedshiftSkyColor(materials.GetColors(), fit.sunIrradiance) * maxon::Max(0.0, GetFloatParameter(sky, REDSHIFT_SKY_MULTIPLIER, 1.0)) *
		multiplier;
	const maxon::Float64 strength = maxon::Max(irradiance.x, maxon::Max(irradiance.y, irradiance.z));
	if (strength <= 0.0 || contributions.diffuse + contributions.reflection + contributions.transmission <= 0.0)
		return;
	BlenderLight light;
	light.type = BLENDERLIGHT::SUN;
	light.energy = strength;
	light.color = irradiance / strength;
	light.angle = SUN_DIAMETER;
	light.useShadow = GetBoolParameter(sky, REDSHIFT_SKY_CAST_SHADOW, true);
	light.rayVisibility = true;
	light.visibleCamera = false;
	light.visibleDiffuse = contributions.diffuse > 0.0;
	light.visibleGlossy = contributions.reflection > 0.0;
	light.visibleTransmission = contributions.transmission > 0.0;
	light.visibleVolumeScatter = contributions.diffuse > 0.0;
	// A matrix that shines from the sun: +Z away from it.
	cinema::Matrix aim;
	aim.sqmat.v3 = -sun;
	aim.sqmat.v1 = Cross(maxon::Abs(sun.y) < 0.999 ? cinema::Vector(0.0, 1.0, 0.0) : cinema::Vector(1.0, 0.0, 0.0), aim.sqmat.v3).GetNormalized();
	aim.sqmat.v2 = Cross(aim.sqmat.v3, aim.sqmat.v1).GetNormalized();
	WriteLight(materials.GetWriter(), Coords::FromDocument(materials.GetDocument()), aim, FormatString("redshift_sky_sun_@", index), light, nullptr);
}

// What Blender is not given of a Redshift Sun & Sky, named once (the measured effects in docs/reference/c4d-sdk.md).
static void NameSkyLimits(MaterialExporter& materials, const cinema::BaseObject* sky)
{
	maxon::String left;
	const auto note = [&left](maxon::Bool differs, const maxon::Char* what)
	{
		if (differs)
			left += left.IsEmpty() ? maxon::String(what) : ", "_s + maxon::String(what);
	};
	// The defaults as the description showed them, rounded: a stored one may differ in a later digit.
	const auto number = [sky](maxon::Int32 id, maxon::Float64 normal) -> maxon::Bool
	{
		return maxon::Abs(GetFloatParameter(sky, id, normal) - normal) > 1e-4;
	};
	const auto color = [sky](maxon::Int32 id, maxon::Float64 normal) -> maxon::Bool
	{
		return (GetVectorParameter(sky, id, cinema::Vector(normal)) - cinema::Vector(normal)).GetLength() > 1e-4;
	};
	note(number(REDSHIFT_SKY_TURBIDITY, 2.0), "Turbidity");
	note(color(REDSHIFT_SKY_GROUND_COLOR, 0.484529), "Ground Color");
	note(number(REDSHIFT_SKY_HORIZON_HEIGHT, 0.0) || number(REDSHIFT_SKY_HORIZON_BLUR, 0.1), "the horizon");
	note(number(REDSHIFT_SKY_REDBLUE_SHIFT, 0.0) || number(REDSHIFT_SKY_SATURATION, 1.0), "the Color Adjustment");
	note(color(REDSHIFT_SKY_TINT, 1.0), "the sun's Tint");
	note(GetBoolParameter(sky, REDSHIFT_SKY_ENABLE_MOON, true) || GetBoolParameter(sky, REDSHIFT_SKY_ENABLE_STARS, true), "the Night Sky");
	note(GetBoolParameter(sky, REDSHIFT_SKY_NONPHYSICAL, false), "Non-Physical Intensity");
	note(GetBoolParameter(sky, REDSHIFT_SKY_FORCE_ALPHA_ZERO, false), "Force Alpha To Zero");
	maxon::Bool linked = false;
	GetRedshiftSkySunDirection(sky, cinema::Matrix(), materials.GetDocument(), linked);
	note(!linked, "the sun's place without a Physical Sun that Redshift joined to the sky (taken from Altitude and Azimuth)");
	SceneWriter& writer = materials.GetWriter();
	writer.Warn(FormatString("Sun & Sky \"@\": rendered as Blender's Sky Texture and a sun light fitted to Redshift's sky; a look-alike (docs/reference/c4d-sdk.md, \"Redshift's Sun & Sky\").",
		sky->GetName()));
	if (left.IsPopulated())
		writer.Warn(FormatString("Sun & Sky \"@\": not translated: @.", sky->GetName(), left));
}

// What of a dome map's file settings (Redshift's file type, drsfile.h) is not read, named. The map is read as a file of
// colours, which is what no colour space, "auto" and sRGB ask for (as a Texture node's: materials/redshift_nodes.cpp).
static void NameDomeMapSettings(SceneWriter& writer, const cinema::BaseObject* dome)
{
	const auto part = [dome](maxon::Int32 id, maxon::Int32 type) -> cinema::GeData
	{
		cinema::GeData data;
		dome->GetParameter(CreateDescID(cinema::DescLevel(REDSHIFT_LIGHT_DOME_TEX0, REDSHIFT_FILE_TYPE, 0), cinema::DescLevel(id, type, 0)), data, cinema::DESCFLAGS_GET::NONE);
		return data;
	};
	const cinema::GeData space = part(REDSHIFT_FILE_COLORSPACE, cinema::DTYPE_STRING);
	const maxon::String spaceName = space.GetType() == cinema::DA_STRING ? maxon::String(space.GetString()) : maxon::String();
	maxon::Int position = 0;
	if (spaceName.IsPopulated() && spaceName != "RS_INPUT_COLORSPACE_SRGB"_s && !spaceName.ToLower().Find("auto"_s, &position))
	{
		writer.Warn(FormatString("Light \"@\": the Color Space \"@\" of its dome map is not translated; the file is read as colours.", dome->GetName(), spaceName));
	}
}

// What the animation settings of a dome map show of the file @p path: the same settings as a Texture node's (materials/redshift_nodes.cpp).
static ImageSequence DomeMapSequence(SceneWriter& writer, const cinema::BaseObject* dome, const maxon::String& path, const cinema::BaseDocument* doc)
{
	const auto part = [dome](maxon::Int32 id, maxon::Int32 type) -> cinema::GeData
	{
		cinema::GeData data;
		dome->GetParameter(CreateDescID(cinema::DescLevel(REDSHIFT_LIGHT_DOME_TEX0, REDSHIFT_FILE_TYPE, 0), cinema::DescLevel(id, type, 0)), data, cinema::DESCFLAGS_GET::NONE);
		return data;
	};
	const auto number = [&part](maxon::Int32 id, maxon::Int32 fallback) -> maxon::Int32
	{
		const cinema::GeData data = part(id, cinema::DTYPE_LONG);
		return data.GetType() == cinema::DA_LONG ? data.GetInt32() : fallback;
	};
	const auto seconds = [&part](maxon::Int32 id) -> maxon::Float64
	{
		const cinema::GeData data = part(id, cinema::DTYPE_TIME);
		return data.GetType() == cinema::DA_TIME ? data.GetTime().Get() : 0.0;
	};
	RedshiftTiming timing;
	timing.mode = number(REDSHIFT_FILE_ANIMATION_MODE, REDSHIFT_FILE_ANIMATION_MODE_OFF);
	timing.timing = number(REDSHIFT_FILE_ANIMATION_TIMING_MODE, 0);
	timing.from = number(REDSHIFT_FILE_ANIMATION_FRAME_START, 0);
	timing.to = number(REDSHIFT_FILE_ANIMATION_FRAME_END, 0);
	timing.rate = number(REDSHIFT_FILE_ANIMATION_FRAME_RATE, 30);
	timing.loops = number(REDSHIFT_FILE_ANIMATION_LOOP_COUNT, 0);
	timing.shift = number(REDSHIFT_FILE_ANIMATION_FRAME_OFFSET, 0);
	timing.begin = seconds(REDSHIFT_FILE_ANIMATION_RANGE_START);
	timing.end = seconds(REDSHIFT_FILE_ANIMATION_RANGE_END);
	maxon::String problem;
	const ImageSequence sequence = GetRedshiftSequence(path, timing, doc, problem);
	if (problem.IsPopulated())
		writer.Warn(FormatString("Light \"@\": the animation of its dome map: @", dome->GetName(), problem));
	return sequence;
}

// A Redshift dome light: its map as a spherical panorama turned with the light, times its Intensity and
// 2^exposure; without a map, its colour times its Intensity. Measured with Redshift 2027.0.0, seen by the camera
// (a probe render of a dome): the Intensity (REDSHIFT_LIGHT_DOME_MULTIPLIER, 12024) multiplies the map and
// the colour alike (2: 2.000, 0.3: 0.300), the exposure only the map (a colour of 0.5 at Intensity 2 and exposure 1
// shows 1.0). In a document with Basic colour management Redshift decodes the colour as a colour parameter (0.5 shows
// 0.214, 2 shows 4.95: the curve continued above 1), not the map. A Sun & Sky has a look of its own (AddRedshiftSkyLook).
static maxon::Result<DomeLook> AddDomeLook(MaterialExporter& materials, NodeGraph& graph, const cinema::BaseObject* dome, const cinema::Matrix& domeMg, maxon::String& images)
{
	iferr_scope;
	if (dome->GetType() == Orssky)
		return AddRedshiftSkyLook(materials, graph, dome, domeMg);

	SceneWriter& writer = materials.GetWriter();
	const maxon::Float64 intensity = maxon::Max(0.0, GetFloatParameter(dome, REDSHIFT_LIGHT_DOME_MULTIPLIER, 1.0));
	DomeLook look;
	look.constant = materials.GetColors().Input(GetVectorParameter(dome, REDSHIFT_LIGHT_DOME_COLOR, cinema::Vector(1.0)));
	look.strength = intensity;
	if (GetIntParameter(dome, REDSHIFT_LIGHT_DOME_MAP_SOURCE, 0) == REDSHIFT_LIGHT_DOME_MAP_SOURCE_SHADER)
		writer.Warn(FormatString("Light \"@\": a shader as the dome's map (\"Map Source\" Shader) is not translated; its Texture or its colour is used.", dome->GetName()));

	const maxon::String path = DomeMapPath(dome);
	if (path.IsEmpty())
		return look;

	// As a path Blender can open: a "file://" URL as its path, a map of the Asset Browser ("asset:///...")
	// copied out of its database, a name looked for as Cinema 4D looks for a bitmap's.
	maxon::String problem;
	const maxon::String resolved = materials.ResolveImagePath(path, problem) iferr_return;
	if (problem.IsPopulated())
		writer.Warn(FormatString("Light \"@\": its dome map: @", dome->GetName(), problem));
	if (resolved.IsEmpty())
		return look;
	const ImageSequence sequence = DomeMapSequence(writer, dome, resolved, materials.GetDocument());
	const maxon::String image = materials.GetFileImageId(resolved, true, NOTOK, sequence.IsSingle() ? nullptr : &sequence) iferr_return;
	NoteImage(images, image);
	if (GetIntParameter(dome, REDSHIFT_LIGHT_DOME_ENVTYPE, 0) != 0)
		writer.Warn(FormatString("Light \"@\": only a spherical dome map is translated; the map is used as one.", dome->GetName()));
	if (GetFloatParameter(dome, REDSHIFT_LIGHT_DOME_HUE0, 0.0) != 0.0 || GetFloatParameter(dome, REDSHIFT_LIGHT_DOME_SATURATION0, 100.0) != 100.0 ||
		GetFloatParameter(dome, REDSHIFT_LIGHT_DOME_TEX0_GAMMA, 1.0) != 1.0)
	{
		writer.Warn(FormatString("Light \"@\": the Hue, Saturation and Gamma of its dome map are not translated; the map is used as it is.", dome->GetName()));
	}
	NameDomeMapSettings(writer, dome);
	// With a texture the colour is not used by Redshift; the exposure scales the image.
	// A dome map runs the other way round than a Sky object's panorama (measured against Redshift);
	// "Flip Horizontal" turns it back.
	look.color = AddPanoramaColor(graph, image, domeMg, !GetBoolParameter(dome, REDSHIFT_LIGHT_DOME_FLIP_HORIZONTAL, false),
		"EQUIRECTANGULAR"_s, maxon::String()) iferr_return;
	look.strength = intensity * maxon::Pow(2.0, GetFloatParameter(dome, REDSHIFT_LIGHT_DOME_EXPOSURE0, 0.0));
	return look;
}

// A Redshift Sun & Sky's contributions: its group "Contribution" (as a dome's) times its "Ray Type Enable" overrides
// (Background for the camera: measured, off the camera sees black and the light stays; Reflection, Refraction and GI with
// their intensities: assumed alike, untested).
static DomeContributions GetSkyContributions(const cinema::BaseObject* sky)
{
	const auto ray = [sky](maxon::Int32 enable, maxon::Int32 intensity) -> maxon::Float64
	{
		return GetBoolParameter(sky, enable, true) ? (intensity != NOTOK ? GetFloatParameter(sky, intensity, 1.0) : 1.0) : 0.0;
	};
	DomeContributions contributions;
	contributions.camera = maxon::Max(0.0, GetFloatParameter(sky, REDSHIFT_SKY_CAMERA_CONTRIBUTION, 1.0) * ray(REDSHIFT_SKY_BACKGROUND, NOTOK));
	contributions.diffuse = maxon::Max(0.0, GetFloatParameter(sky, REDSHIFT_SKY_DIFFUSE_CONTRIBUTION, 1.0));
	contributions.reflection = maxon::Max(0.0, GetFloatParameter(sky, REDSHIFT_SKY_REFLECTION_CONTRIBUTION, 1.0) * ray(REDSHIFT_SKY_REFLECTION, REDSHIFT_SKY_REFLECTION_INTENSITY));
	contributions.transmission = maxon::Max(0.0, GetFloatParameter(sky, REDSHIFT_SKY_TRANSMISSION_CONTRIBUTION, 1.0) *
		ray(REDSHIFT_SKY_REFRACTION, REDSHIFT_SKY_REFRACTION_INTENSITY));
	contributions.gi = maxon::Max(0.0, GetFloatParameter(sky, REDSHIFT_SKY_GI_CONTRIBUTION, 1.0) * ray(REDSHIFT_SKY_GI, REDSHIFT_SKY_GI_INTENSITY));
	return contributions;
}

DomeContributions GetDomeContributions(const cinema::BaseObject* dome)
{
	if (dome && dome->GetType() == Orssky)
		return GetSkyContributions(dome);
	DomeContributions contributions;
	// Redshift 3.6.04 (Cinema 4D 2024) shows a dome to the camera whatever its Camera contribution (measured: 0 and 2 both
	// showed 1.0); its other contributions act as 2027's.
	contributions.camera = IsRedshift2026OrNewer(dome) ? maxon::Max(0.0, GetFloatParameter(dome, REDSHIFT_CAMERA_CONTRIBUTION, 1.0)) : 1.0;
	contributions.diffuse = maxon::Max(0.0, GetFloatParameter(dome, REDSHIFT_LIGHT_DIFFUSE_RAY_CONTRIBUTION_SCALE, 1.0));
	contributions.reflection = maxon::Max(0.0, GetFloatParameter(dome, REDSHIFT_LIGHT_REFLECTION_RAY_CONTRIBUTION_SCALE, 1.0));
	contributions.transmission = maxon::Max(0.0, GetFloatParameter(dome, REDSHIFT_LIGHT_TRANSMISSION_RAY_CONTRIBUTION_SCALE, 1.0));
	contributions.gi = maxon::Max(0.0, GetFloatParameter(dome, REDSHIFT_LIGHT_INDIRECT_RAY_CONTRIBUTION_SCALE, 1.0));
	return contributions;
}

EnvironmentRoles GetDomeRoles(const cinema::BaseObject* dome)
{
	const DomeContributions contributions = GetDomeContributions(dome);
	EnvironmentRoles roles;
	roles.camera = contributions.camera > 0.0;
	roles.lighting = contributions.Lights();
	return roles;
}

// A number for a node's input: a node's output, or a constant while `output` is not valid.
struct NodeNumber
{
	NodeOutput output;
	maxon::Float64 constant = 1.0;
};

// A Math node of @p operation on @p a (a node's output) and @p b, @p c (each a node's output or a constant).
static maxon::Result<NodeNumber> AddMath(NodeGraph& graph, const maxon::Char* operation, const NodeOutput& a, const NodeNumber& b, const NodeNumber& c = NodeNumber())
{
	iferr_scope;
	const maxon::Int math = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(math, "operation", maxon::String(operation));
	graph.Link(a, math, "Value") iferr_return;
	const NodeNumber* const operands[] = { &b, &c };
	const maxon::Char* const sockets[] = { "Value_001", "Value_002" };
	for (maxon::Int i = 0; i < 2; ++i)
	{
		if (operands[i]->output.IsValid())
		{
			graph.Link(operands[i]->output, math, sockets[i]) iferr_return;
		}
		else
		{
			graph.SetInput(math, sockets[i], operands[i]->constant);
		}
	}
	return NodeNumber { NodeOutput { math, "Value"_s }, 1.0 };
}

static NodeNumber Constant(maxon::Float64 value)
{
	return NodeNumber { NodeOutput(), value };
}

// The scale of a dome's light for a ray that is no camera ray (measured in Redshift 2027.0.0 and, for what Light Path
// tells, in Blender 5.2.3, with probe renders of both). Redshift scales the light by the surface
// that receives it: Diffuse on a diffuse surface, Reflection in a reflection, Transmission through a refraction, and
// Diffuse times Global Illumination for the light a diffuse surface gets by anything but its own direct ray (another
// diffuse surface, also a mirror: a floor beside a mirror ball loses that light with GI 0). In Light Path's terms:
//   I  = Diffuse Depth > 1.5, or a glossy ray after a diffuse bounce (Is Glossy Ray and Diffuse Depth > 0.5): GI
//   G  = a glossy ray before any diffuse bounce (Is Glossy Ray - its part in I): Reflection, or Transmission through a
//        surface (Cycles' Is Glossy Ray counts refraction too: r + Is Transmission Ray (t - r))
//   scale = d + I d (g - 1) + G (glossy - d)
// Light Cycles samples from a world that varies for a surface sees no ray kind and a Diffuse Depth one less: it gets the
// Diffuse scale (or the GI one at depth), rough reflections included. Eevee's world has no depth (Diffuse Depth is 0) and tells refraction from
// reflection not (its Is Transmission Ray is its Is Glossy Ray): there it is d + Is Glossy Ray (r - d). A constant when
// nothing depends on the ray.
static maxon::Result<NodeNumber> AddDomeLightScale(NodeGraph& graph, maxon::Int& path, const DomeContributions& contributions, maxon::Bool eevee)
{
	iferr_scope;
	const maxon::Float64 d = contributions.diffuse;
	const maxon::Bool glossyApart = contributions.reflection != d || (!eevee && contributions.transmission != d);
	const maxon::Bool gi = !eevee && contributions.gi != 1.0 && d > 0.0;
	if (!glossyApart && !gi)
		return Constant(d);
	if (path == NOTOK)
	{
		path = graph.Add("ShaderNodeLightPath") iferr_return;
	}
	const NodeOutput isGlossy { path, "Is Glossy Ray"_s };
	NodeNumber primaryGlossy { isGlossy, 1.0 };
	NodeNumber indirect;
	if (!eevee)
	{
		// Light sampled from the world for a surface sees no ray kind and a Diffuse Depth one less than the ray that leaves
		// the surface (measured: the GI rule exact with the count raised by 1 - the kinds, light sampled or not). The depth
		// of the diffuse bounces before the dome: Diffuse Depth + (1 - Is Camera Ray - Is Diffuse Ray - Is Glossy Ray -
		// Is Volume Scatter Ray).
		NodeNumber kinds { NodeOutput { path, "Is Camera Ray"_s }, 1.0 };
		for (const maxon::Char* kind : { "Is Diffuse Ray", "Is Glossy Ray", "Is Volume Scatter Ray" })
		{
			kinds = AddMath(graph, "ADD", kinds.output, NodeNumber { NodeOutput { path, maxon::String(kind) }, 1.0 }) iferr_return;
		}
		const NodeNumber sampled = AddMath(graph, "MULTIPLY_ADD", kinds.output, Constant(-1.0), Constant(1.0)) iferr_return;
		const NodeNumber depth = AddMath(graph, "ADD", NodeOutput { path, "Diffuse Depth"_s }, sampled) iferr_return;
		const NodeNumber diffused = AddMath(graph, "GREATER_THAN", depth.output, Constant(0.5)) iferr_return;
		const NodeNumber glossyAfter = AddMath(graph, "MULTIPLY", diffused.output, NodeNumber { isGlossy, 1.0 }) iferr_return;
		primaryGlossy = AddMath(graph, "SUBTRACT", isGlossy, glossyAfter) iferr_return;
		if (gi)
		{
			const NodeNumber deeper = AddMath(graph, "GREATER_THAN", depth.output, Constant(1.5)) iferr_return;
			indirect = AddMath(graph, "MAXIMUM", deeper.output, glossyAfter) iferr_return;
		}
	}
	NodeNumber scale = Constant(d);
	if (indirect.output.IsValid())
	{
		scale = AddMath(graph, "MULTIPLY_ADD", indirect.output, Constant(d * (contributions.gi - 1.0)), Constant(d)) iferr_return;
	}
	if (glossyApart)
	{
		NodeNumber glossy = Constant(contributions.reflection);
		if (!eevee && contributions.transmission != contributions.reflection)
		{
			glossy = AddMath(graph, "MULTIPLY_ADD", NodeOutput { path, "Is Transmission Ray"_s }, Constant(contributions.transmission - contributions.reflection),
				Constant(contributions.reflection)) iferr_return;
		}
		NodeNumber difference = Constant(glossy.constant - d);
		if (glossy.output.IsValid())
		{
			difference = AddMath(graph, "SUBTRACT", glossy.output, Constant(d)) iferr_return;
		}
		if (primaryGlossy.output.IsValid() && difference.output.IsValid())
		{
			const NodeNumber term = AddMath(graph, "MULTIPLY", primaryGlossy.output, difference) iferr_return;
			if (scale.output.IsValid())
			{
				scale = AddMath(graph, "ADD", scale.output, term) iferr_return;
			}
			else
			{
				scale = AddMath(graph, "ADD", term.output, scale) iferr_return;
			}
		}
		else
		{
			scale = AddMath(graph, "MULTIPLY_ADD", primaryGlossy.output, difference, scale) iferr_return;
		}
	}
	return scale;
}

// One dome as a Background: its look at its strength times @p scale.
static maxon::Result<NodeOutput> AddDomeBackground(NodeGraph& graph, const DomeLook& look, const NodeNumber& scale)
{
	iferr_scope;
	const maxon::Int background = graph.Add("ShaderNodeBackground") iferr_return;
	if (look.color.IsValid())
	{
		graph.Link(look.color, background, "Color") iferr_return;
	}
	else
	{
		graph.SetInput(background, "Color", look.constant);
	}
	if (scale.output.IsValid())
	{
		const maxon::Int product = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(product, "operation", "MULTIPLY"_s);
		graph.Link(scale.output, product, "Value") iferr_return;
		graph.SetInput(product, "Value_001", look.strength);
		graph.Link(NodeOutput { product, "Value"_s }, background, "Strength") iferr_return;
	}
	else
	{
		graph.SetInput(background, "Strength", look.strength * scale.constant);
	}
	return NodeOutput { background, "Background"_s };
}

// The sum of shaders (Add Shader), or black for none.
static maxon::Result<NodeOutput> AddShaderSum(NodeGraph& graph, const maxon::BaseArray<NodeOutput>& shaders)
{
	iferr_scope;
	if (shaders.IsEmpty())
		return AddBackground(graph, cinema::Vector(0.0), 0.0);
	NodeOutput sum = shaders[0];
	for (maxon::Int i = 1; i < shaders.GetCount(); ++i)
	{
		const maxon::Int add = graph.Add("ShaderNodeAddShader") iferr_return;
		graph.Link(sum, add, maxon::Int(0)) iferr_return;
		graph.Link(shaders[i], add, maxon::Int(1)) iferr_return;
		sum = NodeOutput { add, "Shader"_s };
	}
	return sum;
}

// What Blender cannot do of a dome that lights the scene, or of a Sun & Sky (@p dome an Orssky), named once per dome.
static void NameDomeLimits(MaterialExporter& materials, const cinema::BaseObject* dome, const DomeContributions& contributions, maxon::Bool mapped)
{
	SceneWriter& writer = materials.GetWriter();
	const maxon::String name = dome->GetName();
	const maxon::Bool eevee = materials.IsEevee();
	// The two kinds have their settings under ids of their own, and the lines their names.
	const maxon::Bool sky = dome->GetType() == Orssky;
	const maxon::String kind = sky ? "Sun & Sky"_s : "Light"_s;
	const maxon::String noun = sky ? "sky"_s : "dome"_s;
	if (sky && !GetBoolParameter(dome, REDSHIFT_SKY_CAST_SHADOW, true))
		writer.Warn(FormatString("Sun & Sky \"@\": \"Cast Shadow\" off is translated for its sun only; Blender's world always casts shadows.", name));
	if (!sky && !GetBoolParameter(dome, REDSHIFT_LIGHT_SHADOW, true))
		writer.Warn(FormatString("Light \"@\": a dome light without shadows (\"Cast Shadow\" off) is not translated; Blender's world always casts them.", name));
	// (A sky's volume contributions have ids of their own, which the plugin does not know.)
	if (!sky && (GetFloatParameter(dome, REDSHIFT_LIGHT_VOLUME_RAY_CONTRIBUTION_SCALE, 1.0) != 1.0 || GetFloatParameter(dome, REDSHIFT_LIGHT_SINGLE_SCATTERING_RAY_CONTRIBUTION_SCALE, 1.0) != 1.0 ||
		GetFloatParameter(dome, REDSHIFT_LIGHT_MULTIPLE_SCATTERING_RAY_CONTRIBUTION_SCALE, 1.0) != 1.0))
	{
		writer.Warn(FormatString("Light \"@\": the dome's Volume, Single and Multiple Scattering contributions are not translated; it lights volumes as by its Diffuse contribution.", name));
	}
	const maxon::Bool apart = contributions.reflection != contributions.diffuse || contributions.transmission != contributions.diffuse;
	if (eevee && materials.GetBlenderVersion() != 0 && materials.GetBlenderVersion() < EEVEE_WORLD_RAYS_VERSION && apart)
	{
		writer.Warn(FormatString("@ \"@\": Eevee of Blender 5.0 does not tell reflection from diffuse light in the world; the @'s Diffuse contribution counts for its Reflection and Transmission too.", kind, name, noun));
	}
	else if (eevee && contributions.transmission != contributions.reflection)
	{
		writer.Warn(FormatString("@ \"@\": Eevee does not tell refraction from reflection in the world; the @'s Reflection contribution counts for its Transmission too.", kind, name, noun));
	}
	if (eevee && contributions.gi != 1.0 && contributions.diffuse > 0.0)
		writer.Warn(FormatString("@ \"@\": the @'s Global Illumination contribution is not translated for Eevee, whose world light does not bounce.", kind, name, noun));
	if (!eevee && mapped && apart && contributions.reflection > 0.0 && contributions.transmission > 0.0)
	{
		writer.Warn(FormatString("@ \"@\": @, Cycles lights rough reflections and refractions by the @'s Diffuse contribution where it samples the world as a light; its Reflection and Transmission contributions are exact in sharp ones.",
			kind, name, sky ? "with a sky"_s : "with a map"_s, noun));
	}
}

// What Blender cannot do of a dome as the camera sees it, named once per dome that asks for the camera's role.
static void NameDomeCameraLimits(MaterialExporter& materials, const cinema::BaseObject* dome)
{
	if (dome->GetType() == Orssky)
		return;
	SceneWriter& writer = materials.GetWriter();
	if (GetBoolParameter(dome, REDSHIFT_LIGHT_DOME_ALPHAREPLACEENABLE, false))
		writer.Warn(FormatString("Light \"@\": the dome's \"Replace Alpha Channel\" is not translated; Blender's world gives the picture no alpha of its own.", dome->GetName()));
	// (Whether the older Redshift hides the dome then was not measured; the newer one's page does not have the switch.)
	if (!IsRedshift2026OrNewer(dome) && !GetBoolParameter(dome, REDSHIFT_DOME_BACKGROUND_SWITCH, true))
		writer.Warn(FormatString("Light \"@\": the dome's \"Background\" switched off is not translated; the camera sees the dome.", dome->GetName()));
}

// The domes of a role (WorldPart kind DOME): every dome of @p domes that asks for it, added. For the camera each times
// its Camera contribution, for the light each times AddDomeLightScale. Each dome's look is added to the graph once
// (@p looks, by the dome's place in @p domes).
static maxon::Result<NodeOutput> AddDomeRole(MaterialExporter& materials, NodeGraph& graph, const maxon::Block<const WorldPart>& domes, maxon::Bool camera,
	maxon::BaseArray<DomeLook>& looks, maxon::BaseArray<maxon::Bool>& looked, maxon::Int& path, maxon::String& images, maxon::Float64 lightMultiplier)
{
	iferr_scope;
	maxon::BaseArray<NodeOutput> shaders;
	for (maxon::Int i = 0; i < domes.GetCount(); ++i)
	{
		const cinema::BaseObject* const dome = domes[i].object;
		const EnvironmentRoles roles = GetDomeRoles(dome);
		if (!(camera ? roles.camera : roles.lighting))
			continue;
		const DomeContributions contributions = GetDomeContributions(dome);
		if (!looked[i])
		{
			looks[i] = AddDomeLook(materials, graph, dome, domes[i].mg, images) iferr_return;
			looked[i] = true;
		}
		NodeNumber scale { NodeOutput(), contributions.camera };
		if (!camera)
		{
			DomeContributions light = contributions;
			if (dome->GetType() == Orssky)
			{
				NameSkyLimits(materials, dome);
				AddSkySun(materials, dome, domes[i].mg, contributions, i, lightMultiplier);
				// Redshift's sky lights diffuse surfaces only through its GI (measured: with GI off the plane got 0 from the
				// sky, its sun as before); what a reflection shows of it then was not measured and stays.
				const cinema::BaseVideoPost* const redshift = FindRedshiftRenderer(materials.GetDocument());
				if (redshift && !GetBoolParameter(redshift, REDSHIFT_RENDERER_GI_ENABLED, true) && light.diffuse > 0.0)
				{
					light.diffuse = 0.0;
					materials.GetWriter().Warn(FormatString("Sun & Sky \"@\": Redshift's Global Illumination is off, so its sky lights diffuse surfaces as in Redshift: not at all (its sun does).",
						dome->GetName()));
				}
			}
			NameDomeLimits(materials, dome, light, looks[i].color.IsValid());
			// Eevee of Blender 5.0 lights diffuse surfaces from the world as its reflections (measured: its Is Diffuse Ray
			// changed nothing, its Is Glossy Ray both; 5.1 to 5.3 tell them apart): one scale for both, the Diffuse one.
			if (materials.IsEevee() && materials.GetBlenderVersion() != 0 && materials.GetBlenderVersion() < EEVEE_WORLD_RAYS_VERSION)
				light.reflection = light.transmission = light.diffuse;
			scale = AddDomeLightScale(graph, path, light, materials.IsEevee()) iferr_return;
		}
		if (camera)
			scale.constant *= looks[i].cameraScale;
		const NodeOutput shader = AddDomeBackground(graph, looks[i], scale) iferr_return;
		shaders.Append(shader) iferr_return;
	}
	return AddShaderSum(graph, shaders);
}

// Whether every dome that asks for both roles is seen by the camera as it lights the scene (the Camera contribution
// equal to a light scale that does not depend on the ray) and no dome asks for one role only: then one sum serves both.
static maxon::Bool DomesSameForBoth(const maxon::Block<const WorldPart>& domes, maxon::Bool eevee)
{
	for (const WorldPart& part : domes)
	{
		const EnvironmentRoles roles = GetDomeRoles(part.object);
		if (roles.camera != roles.lighting || part.object->GetType() == Orssky)
			return false;
		if (!roles.camera)
			continue;
		const DomeContributions c = GetDomeContributions(part.object);
		if (c.reflection != c.diffuse || (!eevee && c.transmission != c.diffuse) || (!eevee && c.gi != 1.0 && c.diffuse > 0.0) || c.camera != c.diffuse)
			return false;
	}
	return true;
}

// The world's ray visibility in Cycles where every dome that lights the scene has a contribution of 0 for a ray kind: exact
// where Light Path is not (light Cycles samples from a map for a surface sees no ray kind; measured).
struct WorldVisibility
{
	maxon::Bool diffuse = true;
	maxon::Bool glossy = true;
	maxon::Bool transmission = true;
	maxon::Bool volumeScatter = true;
};

// Diffuse off is Redshift's Diffuse 0 exactly (its GI is Diffuse times GI). Glossy and transmission off also take the
// world out of a reflection a diffuse surface gets (a floor beside a mirror ball), which Redshift keeps as GI: so only
// where a dome with a map lights, whose light Cycles samples for rough reflections without telling their kind.
static WorldVisibility DomeVisibility(const maxon::Block<const WorldPart>& domes)
{
	WorldVisibility visibility;
	visibility.diffuse = visibility.glossy = visibility.transmission = false;
	maxon::Bool any = false;
	maxon::Bool mapped = false;
	for (const WorldPart& part : domes)
	{
		if (!GetDomeRoles(part.object).lighting)
			continue;
		any = true;
		mapped |= DomeHasMap(part.object);
		const DomeContributions c = GetDomeContributions(part.object);
		visibility.diffuse |= c.diffuse > 0.0;
		visibility.glossy |= c.reflection > 0.0;
		visibility.transmission |= c.transmission > 0.0;
	}
	if (!any)
		return WorldVisibility();
	if (!mapped)
		visibility.glossy = visibility.transmission = true;
	return visibility;
}

// Cinema 4D's Background object (0.3.0): what the camera sees where nothing else is, unlit. Measured with the Standard
// renderer in an OCIO document (a probe render of a Background object): its material's colour channel (the colour
// times its brightness: 2 gives twice) and its luminance channel added ((0.8, 0.2, 0.1) and (0.1, 0.7, 0.2) show
// (0.9, 0.9, 0.3)), the same under a light; without a material the grey of an object without one (0.604 in 2027). A
// shader in either channel is not translated (named); its plain colour counts.
static maxon::Result<NodeOutput> AddBackgroundObject(MaterialExporter& materials, NodeGraph& graph, const cinema::BaseObject* background, cinema::BaseMaterial* material)
{
	iferr_scope;

	SceneWriter& writer = materials.GetWriter();
	const DocumentColors& colors = materials.GetColors();
	if (!material || material->GetType() != Mmaterial)
	{
		if (material)
		{
			writer.Warn(FormatString("Background \"@\": only classic materials are translated for the Background object; it shows the grey of an object without a material.",
				background->GetName()));
		}
		return AddBackground(graph, cinema::Vector(colors.IsOcio() ? DEFAULT_GREY_OCIO : 0.604), 1.0);
	}
	struct Channel
	{
		maxon::Int32 use;
		maxon::Int32 color;
		maxon::Int32 brightness;
		maxon::Int32 shader;
		maxon::Bool on;              // the switch's default
		const maxon::Char* name;
	};
	static const Channel CHANNELS[] = {
		{ MATERIAL_USE_COLOR, MATERIAL_COLOR_COLOR, MATERIAL_COLOR_BRIGHTNESS, MATERIAL_COLOR_SHADER, true, "Color" },
		{ MATERIAL_USE_LUMINANCE, MATERIAL_LUMINANCE_COLOR, MATERIAL_LUMINANCE_BRIGHTNESS, MATERIAL_LUMINANCE_SHADER, false, "Luminance" } };
	cinema::Vector color(0.0);
	for (const Channel& channel : CHANNELS)
	{
		if (!GetBoolParameter(material, channel.use, channel.on))
			continue;
		color += colors.Input(GetVectorParameter(material, channel.color, cinema::Vector(1.0)) * GetFloatParameter(material, channel.brightness, 1.0));
		if (cinema::BaseShader* const shader = GetShaderParameter(material, channel.shader, materials.GetDocument()))
		{
			writer.Warn(FormatString("Background \"@\": the @ shader in the @ channel of its material is not translated; the channel's plain colour is shown.",
				background->GetName(), shader->GetTypeName(), maxon::String(channel.name)));
		}
	}
	return AddBackground(graph, color, 1.0);
}

// --- the Cycles Environment object -------------------------------------------------------------------

// Its settings that are settings of Blender's nodes, in the nodes' order. Only the parameter ids are
// written here (they are stored in scenes); what each setting is comes from the node table.
static const EnvironmentNodeSetting ENVIRONMENT_NODE_SETTINGS[] =
{
	{ CYCLESENV_SKY_TYPE, "ShaderNodeTexSky", "sky_type" },
	{ CYCLESENV_SKY_SUN_DISC, "ShaderNodeTexSky", "sun_disc" },
	{ CYCLESENV_SKY_SUN_SIZE, "ShaderNodeTexSky", "sun_size" },
	{ CYCLESENV_SKY_SUN_INTENSITY, "ShaderNodeTexSky", "sun_intensity" },
	{ CYCLESENV_SKY_SUN_ELEVATION, "ShaderNodeTexSky", "sun_elevation" },
	{ CYCLESENV_SKY_SUN_ROTATION, "ShaderNodeTexSky", "sun_rotation" },
	{ CYCLESENV_SKY_ALTITUDE, "ShaderNodeTexSky", "altitude" },
	{ CYCLESENV_SKY_AIR_DENSITY, "ShaderNodeTexSky", "air_density" },
	{ CYCLESENV_SKY_AEROSOL_DENSITY, "ShaderNodeTexSky", "aerosol_density" },
	{ CYCLESENV_SKY_OZONE_DENSITY, "ShaderNodeTexSky", "ozone_density" },
	{ CYCLESENV_SKY_TURBIDITY, "ShaderNodeTexSky", "turbidity" },
	{ CYCLESENV_SKY_GROUND_ALBEDO, "ShaderNodeTexSky", "ground_albedo" },
	{ CYCLESENV_HDRI_COLORSPACE, "ShaderNodeTexEnvironment", "image.colorspace" },
	{ CYCLESENV_HDRI_PROJECTION, "ShaderNodeTexEnvironment", "projection" },
	{ CYCLESENV_HDRI_INTERPOLATION, "ShaderNodeTexEnvironment", "interpolation" },
};

maxon::Block<const EnvironmentNodeSetting> GetEnvironmentNodeSettings()
{
	return maxon::Block<const EnvironmentNodeSetting>(ENVIRONMENT_NODE_SETTINGS, SIZEOF(ENVIRONMENT_NODE_SETTINGS) / SIZEOF(ENVIRONMENT_NODE_SETTINGS[0]));
}

const CyclesProperty* FindEnvironmentProperty(const EnvironmentNodeSetting& setting)
{
	for (const CyclesNode& node : GetCyclesNodes())
	{
		if (maxon::CString(node.type) != maxon::CString(setting.node))
			continue;
		for (maxon::Int i = 0; i < node.propertyCount; ++i)
		{
			if (maxon::CString(node.properties[i].identifier) == maxon::CString(setting.identifier))
				return &node.properties[i];
		}
	}
	return nullptr;
}

maxon::Result<maxon::BaseArray<EnvironmentOption>> GetEnvironmentOptions(const CyclesProperty& property)
{
	iferr_scope;
	maxon::BaseArray<EnvironmentOption> options;
	maxon::BaseArray<maxon::String> items;
	maxon::String(property.items).Split(";"_s, true, items) iferr_return;
	for (const maxon::String& item : items)
	{
		maxon::BaseArray<maxon::String> parts;
		item.Split("|"_s, false, parts) iferr_return;
		if (parts.IsEmpty())
			continue;
		EnvironmentOption option;
		option.identifier = parts[0];
		option.label = parts.GetCount() > 1 ? parts[1] : parts[0];
		if (parts.GetCount() > 2)
		{
			iferr (option.since = parts[2].ToInt32())
				option.since = 0;
		}
		options.Append(std::move(option)) iferr_return;
	}
	return options;
}

const cinema::BaseMaterial* GetEnvironmentWorldMaterial(const cinema::BaseObject* environment, maxon::Int* count)
{
	// As texture tags stack, a later tag covers an earlier one: the last world material counts.
	const cinema::BaseMaterial* found = nullptr;
	maxon::Int worlds = 0;
	for (const cinema::BaseTag* tag = environment ? environment->GetFirstTag() : nullptr; tag; tag = tag->GetNext())
	{
		if (!tag->IsInstanceOf(Ttexture))
			continue;
		const cinema::BaseMaterial* const material = static_cast<const cinema::TextureTag*>(tag)->GetMaterial();
		if (IsCyclesWorldMaterial(material))
		{
			found = material;
			++worlds;
		}
	}
	if (count)
		*count = worlds;
	return found;
}

// What the texture tags of an environment hold that it does not use: materials that are no world
// material, a world material on a type that is not Material, more than one world material. One line each.
static void NameEnvironmentTags(SceneWriter& writer, const cinema::BaseObject* environment, maxon::Bool materialType)
{
	maxon::Int worlds = 0;
	GetEnvironmentWorldMaterial(environment, &worlds);
	for (const cinema::BaseTag* tag = environment->GetFirstTag(); tag; tag = tag->GetNext())
	{
		if (!tag->IsInstanceOf(Ttexture))
			continue;
		const cinema::BaseMaterial* const material = static_cast<const cinema::TextureTag*>(tag)->GetMaterial();
		if (material && !IsCyclesWorldMaterial(material))
		{
			writer.Warn(FormatString("Environment \"@\": the material \"@\" on it is no Cycles world material (a material of Cycles nodes with a World Output) and is not used.",
				environment->GetName(), material->GetName()));
		}
	}
	if (!materialType && worlds > 0)
	{
		writer.Warn(FormatString("Environment \"@\" has a world material but its type is not Material; set the type to Material to use it.", environment->GetName()));
	}
	else if (materialType && worlds > 1)
	{
		writer.Warn(FormatString("Environment \"@\" has @ world materials; the last texture tag's is used, as a later tag covers an earlier one.", environment->GetName(), worlds));
	}
}

// The Material type: the world of the Cycles world material on the object's texture tag (dragged there
// as any material). Its own nodes decide everything: the object's rotation and strength do not apply.
static maxon::Result<NodeOutput> AddEnvironmentMaterial(MaterialExporter& materials, NodeGraph& graph, const cinema::BaseObject* environment,
	const cinema::Vector& defaultColor, maxon::Float64 defaultStrength)
{
	iferr_scope;
	SceneWriter& writer = materials.GetWriter();
	cinema::BaseMaterial* const material = const_cast<cinema::BaseMaterial*>(GetEnvironmentWorldMaterial(environment, nullptr));
	if (!material)
	{
		writer.Warn(FormatString("Environment \"@\": its type is Material but it has no Cycles world material; the Render Settings' world is used.", environment->GetName()));
		return AddBackground(graph, materials.GetColors().Input(defaultColor), defaultStrength);
	}
	NodeOutput surface;
	NodeOutput displacement;
	CyclesMaterialSettings settings;
	CyclesWorldOutputs world;
	BuildCyclesNodeSurface(materials, graph, material, surface, displacement, settings, &world) iferr_return;
	if (!world.found)
	{
		// No World Output is for the engine that renders (their Target): said by BuildCyclesNodeSurface.
		return AddBackground(graph, cinema::Vector(0.0), 0.0);
	}
	if (!world.surface.IsValid())
	{
		writer.Warn(FormatString("Environment \"@\": nothing is wired into the Surface of the World Output of \"@\"; the world is black.", environment->GetName(), material->GetName()));
		return AddBackground(graph, cinema::Vector(0.0), 0.0);
	}
	if (world.volume.IsValid())
		writer.Warn(FormatString("Environment \"@\": the Volume of the World Output of \"@\" is not used; the World Fog tab gives the world's fog.", environment->GetName(), material->GetName()));
	return world.surface;
}


maxon::Bool IsEnvironmentSwitchedOn(const cinema::BaseObject* environment)
{
	return environment && environment->GetDeformMode();
}

EnvironmentRoles GetEnvironmentRoles(const cinema::BaseObject* environment)
{
	EnvironmentRoles roles;
	if (!IsEnvironmentSwitchedOn(environment))
		return roles;
	roles.camera = GetBoolParameter(environment, CYCLESENV_SEEN_BY_CAMERA, true);
	roles.lighting = GetBoolParameter(environment, CYCLESENV_LIGHTS_SCENE, true);
	roles.fog = GetBoolParameter(environment, CYCLESENV_FOG_ENABLE, false);
	return roles;
}

const cinema::BaseObject* GetEnvironmentSunLight(const cinema::BaseObject* environment, const cinema::BaseDocument* doc, maxon::Bool& notALight)
{
	notALight = false;
	if (!environment || !doc)
		return nullptr;
	const cinema::GeData data = GetParameterData(environment, CYCLESENV_SKY_SUN_LIGHT);
	const cinema::BaseList2D* const linked = data.GetType() == cinema::DA_ALIASLINK ? data.GetLink(doc) : nullptr;
	if (!linked)
		return nullptr;
	const maxon::Int32 type = linked->GetType();
	if (type != Olight && type != Orslight && type != ID_LIGHT_OBJECT)
	{
		notALight = true;
		return nullptr;
	}
	return static_cast<const cinema::BaseObject*>(linked);
}

// The sun of the settings (elevation and rotation as Blender's, in the object's axes) turned by the
// object: a unit direction in Cinema 4D's axes. Blender puts the sun at (cos e sin r, cos e cos r, sin e)
// in its own axes (rotation 0 towards +Y, 90° towards +X; Cycles' svm_sky.h with the node's
// simplify_settings), which is (cos e sin r, sin e, cos e cos r) in Cinema 4D's. With a light linked, the
// sun lies where the light shines from: against its +Z axis, along which Cinema 4D's lights, Redshift's and
// the Cycles Light shine (scene/coords.h, AimedMatrix), in the world.
cinema::Vector GetEnvironmentSunDirection(const cinema::BaseObject* environment, const cinema::Matrix& mg, const cinema::BaseDocument* doc)
{
	maxon::Bool notALight = false;
	if (const cinema::BaseObject* const light = GetEnvironmentSunLight(environment, doc, notALight))
	{
		const cinema::Vector shines = light->GetMg().sqmat.v3;
		if (shines.GetLength() > 0.0)
			return -shines.GetNormalized();
	}
	const maxon::Float64 elevation = GetFloatParameter(environment, CYCLESENV_SKY_SUN_ELEVATION, 0.0);
	const maxon::Float64 rotation = GetFloatParameter(environment, CYCLESENV_SKY_SUN_ROTATION, 0.0);
	const cinema::Vector local(maxon::Cos(elevation) * maxon::Sin(rotation), maxon::Sin(elevation), maxon::Cos(elevation) * maxon::Cos(rotation));
	const cinema::Vector world = mg.sqmat.v1.GetNormalized() * local.x + mg.sqmat.v2.GetNormalized() * local.y + mg.sqmat.v3.GetNormalized() * local.z;
	return world.GetLength() > 0.0 ? world.GetNormalized() : cinema::Vector(0.0, 1.0, 0.0);
}

static maxon::String NumberJson(maxon::Float64 value)
{
	return maxon::String::FloatToString(value, -1, 9);
}

static maxon::Result<NodeOutput> AddSkyTexture(MaterialExporter& materials, NodeGraph& graph, const cinema::BaseObject* environment, const cinema::Matrix& mg, maxon::Float64 strength)
{
	iferr_scope;

	SceneWriter& writer = materials.GetWriter();
	const maxon::Int32 blender = materials.GetBlenderVersion();
	const maxon::Int sky = graph.Add("ShaderNodeTexSky") iferr_return;
	const maxon::Int background = graph.Add("ShaderNodeBackground") iferr_return;

	maxon::Bool notALight = false;
	GetEnvironmentSunLight(environment, materials.GetDocument(), notALight);
	if (notALight)
		writer.Warn(FormatString("Environment \"@\": the object linked as the sun is no light; the Sky Texture's own sun is used.", environment->GetName()));
	// The sun turned by the object (or the linked light's), as Blender's elevation and rotation (and direction, for the older skies).
	const cinema::Vector sun = GetEnvironmentSunDirection(environment, mg, materials.GetDocument());
	const maxon::Float64 elevation = maxon::ASin(maxon::ClampValue(sun.y, -1.0, 1.0));
	maxon::Float64 rotation = maxon::ATan2(sun.x, sun.z);
	if (rotation < 0.0)
		rotation += 2.0 * maxon::PI;

	for (const EnvironmentNodeSetting& setting : GetEnvironmentNodeSettings())
	{
		if (maxon::CString(setting.node) != "ShaderNodeTexSky"_cs)
			continue;
		const CyclesProperty* const property = FindEnvironmentProperty(setting);
		if (!property)
			continue;
		if (blender != 0 && property->since > blender)
		{
			writer.Warn(FormatString("Environment \"@\": the Sky Texture's @ needs Blender @ or newer and is left out.", environment->GetName(),
				maxon::String(property->label), BlenderVersionName(property->since)));
			continue;
		}
		switch (property->kind)
		{
			case 'e':
			{
				const maxon::BaseArray<EnvironmentOption> options = GetEnvironmentOptions(*property) iferr_return;
				const maxon::Int32 index = GetIntParameter(environment, setting.id, 0);
				if (index < 0 || index >= options.GetCount())
					break;
				const EnvironmentOption& option = options[index];
				if (blender != 0 && option.since > blender)
				{
					writer.Warn(FormatString("Environment \"@\": the Sky Texture's @ \"@\" needs Blender @ or newer; Blender's default is used.", environment->GetName(),
						maxon::String(property->label), option.label, BlenderVersionName(option.since)));
					break;
				}
				graph.SetProperty(sky, property->identifier, option.identifier);
				break;
			}
			case 'b':
				graph.SetProperty(sky, property->identifier, GetBoolParameter(environment, setting.id, property->number != 0.0));
				break;
			default:
			{
				maxon::Float64 value = GetFloatParameter(environment, setting.id, property->number);
				if (setting.id == CYCLESENV_SKY_SUN_ELEVATION)
					value = elevation;
				else if (setting.id == CYCLESENV_SKY_SUN_ROTATION)
					value = rotation;
				graph.SetPropertyJson(sky, property->identifier, NumberJson(value));
				break;
			}
		}
	}
	// Preetham and Hosek / Wilkie take the sun as a direction (Blender's axes), which the node table does
	// not list (it is no setting of the node's panel but a widget): the same sun.
	graph.SetPropertyJson(sky, "sun_direction", FormatString("[@, @, @]", NumberJson(sun.x), NumberJson(sun.z), NumberJson(sun.y)));
	graph.SetInput(background, "Strength", strength);
	graph.Link(NodeOutput { sky, "Color"_s }, background, "Color") iferr_return;
	return NodeOutput { background, "Background"_s };
}

// An option of the HDRI's settings as Blender's identifier, or empty.
static maxon::Result<maxon::String> HdriOption(const cinema::BaseObject* environment, maxon::Int32 id)
{
	iferr_scope;
	for (const EnvironmentNodeSetting& setting : GetEnvironmentNodeSettings())
	{
		if (setting.id != id)
			continue;
		const CyclesProperty* const property = FindEnvironmentProperty(setting);
		if (!property)
			return maxon::String();
		const maxon::BaseArray<EnvironmentOption> options = GetEnvironmentOptions(*property) iferr_return;
		const maxon::Int32 index = GetIntParameter(environment, id, 0);
		return index >= 0 && index < options.GetCount() ? options[index].identifier : maxon::String();
	}
	return maxon::String();
}

// The label of an option of the HDRI's colour space: for the named spaces Blender's name (tools/make_nodes.py, IMAGE_COLORSPACES).
static maxon::String HdriOptionLabel(const maxon::String& option)
{
	for (const EnvironmentNodeSetting& setting : GetEnvironmentNodeSettings())
	{
		if (setting.id != CYCLESENV_HDRI_COLORSPACE)
			continue;
		const CyclesProperty* const property = FindEnvironmentProperty(setting);
		return property ? GetCyclesOptionLabel(*property, option) : maxon::String();
	}
	return maxon::String();
}

// A Cycles Environment: its type's world.
static maxon::Result<NodeOutput> AddEnvironment(MaterialExporter& materials, NodeGraph& graph, const cinema::BaseObject* environment, const cinema::Matrix& mg,
	const cinema::Vector& defaultColor, maxon::Float64 defaultStrength, maxon::String& images)
{
	iferr_scope;

	SceneWriter& writer = materials.GetWriter();
	const maxon::Float64 strength = GetFloatParameter(environment, CYCLESENV_STRENGTH, 1.0);
	const maxon::Int32 type = GetIntParameter(environment, CYCLESENV_TYPE, CYCLESENV_TYPE_SKY);
	NameEnvironmentTags(writer, environment, type == CYCLESENV_TYPE_MATERIAL);
	switch (type)
	{
		case CYCLESENV_TYPE_SKY:
			return AddSkyTexture(materials, graph, environment, mg, strength);
		case CYCLESENV_TYPE_HDRI:
		{
			const cinema::Filename file = GetFilenameParameter(environment, CYCLESENV_HDRI_FILE);
			if (!file.IsPopulated())
			{
				writer.Warn(FormatString("Environment \"@\": no HDRI file is chosen; the world is black.", environment->GetName()));
				return AddBackground(graph, cinema::Vector(0.0), 0.0);
			}
			// Found as a bitmap's file is: next to the document, in its "tex" folder, in the search paths.
			cinema::Filename resolved;
			maxon::Int urlMark = 0;
			if (file.GetString().Find("://"_s, &urlMark))
			{
				// A file of the Asset Browser: copied out, so that Blender can open it.
				maxon::String problem;
				const maxon::String copied = materials.ResolveImagePath(file.GetString(), problem) iferr_return;
				if (problem.IsPopulated())
					writer.Warn(FormatString("Environment \"@\": its HDRI file: @", environment->GetName(), problem));
				resolved = cinema::Filename(copied.IsPopulated() ? copied : file.GetString());
			}
			else if (!cinema::GenerateTexturePath(materials.GetDocument()->GetDocumentPath(), file, cinema::Filename(), &resolved))
			{
				resolved = file;
				writer.Warn(FormatString("Environment \"@\": the HDRI file \"@\" was not found.", environment->GetName(), file.GetString()));
			}
			const maxon::String colorSpace = HdriOption(environment, CYCLESENV_HDRI_COLORSPACE) iferr_return;
			// "Color", "Non-Color", or (the table's options since 0.4.0) one of Blender's colour spaces by name: its label.
			const maxon::String namedSpace = colorSpace != "COLOR"_s && colorSpace != "DATA"_s ? HdriOptionLabel(colorSpace) : maxon::String();
			maxon::String image;
			if (namedSpace.IsPopulated())
			{
				image = materials.GetFileImageIdAs(resolved.GetString(), namedSpace) iferr_return;
			}
			else
			{
				image = materials.GetFileImageId(resolved.GetString(), colorSpace != "DATA"_s) iferr_return;
			}
			NoteImage(images, image);
			maxon::String projection = HdriOption(environment, CYCLESENV_HDRI_PROJECTION) iferr_return;
			if (projection.IsEmpty())
				projection = "EQUIRECTANGULAR"_s;
			const maxon::String interpolation = HdriOption(environment, CYCLESENV_HDRI_INTERPOLATION) iferr_return;
			// Turned as a Sky object's panorama is, so that one file shows the same on either.
			return AddPanorama(graph, image, mg, strength, projection, interpolation);
		}
		case CYCLESENV_TYPE_MATERIAL:
			return AddEnvironmentMaterial(materials, graph, environment, defaultColor, defaultStrength);
		default:
		{
			const cinema::Vector color = materials.GetColors().Input(GetVectorParameter(environment, CYCLESENV_COLOR, cinema::Vector(0.05)));
			return AddBackground(graph, color, strength);
		}
	}
}

// One part's world, or black for a role nothing fills. (Redshift's domes are AddDomeWorld's: added up, with their contributions.)
static maxon::Result<NodeOutput> AddPart(MaterialExporter& materials, NodeGraph& graph, const WorldPart& part, const cinema::Vector& defaultColor,
	maxon::Float64 defaultStrength, maxon::String& images)
{
	switch (part.kind)
	{
		case WORLDPART::SKY: return AddSkyObject(materials, graph, part.object, part.mg, part.material, images);
		case WORLDPART::ENVIRONMENT: return AddEnvironment(materials, graph, part.object, part.mg, defaultColor, defaultStrength, images);
		case WORLDPART::BACKGROUND: return AddBackgroundObject(materials, graph, part.object, part.material);
		case WORLDPART::OCTANE: return AddOctaneEnvironment(materials, graph, part.object, part.mg);
		case WORLDPART::CYCLES4D: return AddCycles4DWorld(materials, graph, part.object, part.material);
		default: return AddBackground(graph, cinema::Vector(0.0), 0.0);
	}
}

// The World Fog of a Cycles Environment: a Principled Volume with the fog object's values (scene/fog_export.cpp).
static maxon::Result<NodeOutput> AddWorldFog(MaterialExporter& materials, NodeGraph& graph, const cinema::BaseObject* environment)
{
	iferr_scope;
	const DocumentColors& colors = materials.GetColors();
	const maxon::Int shader = graph.Add("ShaderNodeVolumePrincipled") iferr_return;
	graph.SetInputJson(shader, "Density Attribute", JsonQuoted(maxon::String()));
	graph.SetInputJson(shader, "Color Attribute", JsonQuoted(maxon::String()));
	graph.SetInputJson(shader, "Temperature Attribute", JsonQuoted(maxon::String()));
	graph.SetInput(shader, "Density", GetFloatParameter(environment, CYCLESENV_FOG_DENSITY, ENVIRONMENT_DEFAULT_FOG_DENSITY));
	graph.SetInput(shader, "Color", colors.Input(GetVectorParameter(environment, CYCLESENV_FOG_COLOR, cinema::Vector(0.5))));
	graph.SetInput(shader, "Anisotropy", GetFloatParameter(environment, CYCLESENV_FOG_ANISOTROPY, 0.0));
	graph.SetInput(shader, "Absorption Color", colors.Input(GetVectorParameter(environment, CYCLESENV_FOG_ABSORPTION_COLOR, cinema::Vector(0.0))));
	graph.SetInput(shader, "Emission Strength", GetFloatParameter(environment, CYCLESENV_FOG_EMISSION_STRENGTH, 0.0));
	graph.SetInput(shader, "Emission Color", colors.Input(GetVectorParameter(environment, CYCLESENV_FOG_EMISSION_COLOR, cinema::Vector(1.0))));
	graph.SetInput(shader, "Blackbody Intensity", 0.0);
	return NodeOutput { shader, "Volume"_s };
}

// Cinema 4D's Environment object's fog (0.3.0). Measured with the Standard renderer (a probe render of
// a plane glowing with a colour 1 to 300 m from the camera): a pixel whose surface lies at the distance d from the
// camera (along the ray: a corner of a wide view counts its own distance) shows surface x (1 - t) + strength x fog x t,
// t = min(1, d / Distance); the strength scales the fog's colour only, the surface fades by t alone (a black plane at
// strength 1, 0.3 and 0.1 gave the fog colour times the strength times t, a white one 1 - t plus that, the strength
// counting before a Basic document's colour conversion as a channel's brightness does; a lit plane
// the same); with "Affect Background" the background is strength x fog, without it untouched. Here a world volume seen
// by camera rays only (Light Path, so light reaching surfaces is not dimmed), a pure absorber of density 1 / (D - d)
// with an emission of strength x fog x that density: its transmittance is 1 - d / D and what it adds strength x fog x
// d / D, exactly the blend, with d Camera Data's View Distance. Past D the density stays at 1000 / D. Eevee gets none:
// its world volume does not follow a surface's distance (measured: every surface vanished into the fog's colour).
static maxon::Result<NodeOutput> AddEnvironmentFog(MaterialExporter& materials, NodeGraph& graph, const cinema::BaseObject* environment)
{
	iferr_scope;
	const Coords coords = Coords::FromDocument(materials.GetDocument());
	const maxon::Float64 distance = maxon::Max(coords.Length(GetFloatParameter(environment, ENVIRONMENT_FOGDISTANCE, 10000.0)), 1e-3);
	const maxon::Float64 strength = maxon::Max(0.0, GetFloatParameter(environment, ENVIRONMENT_FOGSTRENGTH, 1.0));
	const maxon::Int camera = graph.Add("ShaderNodeCameraData") iferr_return;
	const maxon::Int rest = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(rest, "operation", "SUBTRACT"_s);
	graph.SetInput(rest, "Value", distance);
	graph.Link(NodeOutput { camera, "View Distance"_s }, rest, "Value_001") iferr_return;
	const maxon::Int nearest = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(nearest, "operation", "MAXIMUM"_s);
	graph.Link(NodeOutput { rest, "Value"_s }, nearest, "Value") iferr_return;
	graph.SetInput(nearest, "Value_001", distance * 0.001);
	const maxon::Int density = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(density, "operation", "DIVIDE"_s);
	graph.SetInput(density, "Value", 1.0);
	graph.Link(NodeOutput { nearest, "Value"_s }, density, "Value_001") iferr_return;
	const maxon::Int path = graph.Add("ShaderNodeLightPath") iferr_return;
	const maxon::Int seen = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(seen, "operation", "MULTIPLY"_s);
	graph.Link(NodeOutput { density, "Value"_s }, seen, "Value") iferr_return;
	graph.Link(NodeOutput { path, "Is Camera Ray"_s }, seen, "Value_001") iferr_return;
	const maxon::Int shader = graph.Add("ShaderNodeVolumePrincipled") iferr_return;
	graph.SetInputJson(shader, "Density Attribute", JsonQuoted(maxon::String()));
	graph.SetInputJson(shader, "Color Attribute", JsonQuoted(maxon::String()));
	graph.SetInputJson(shader, "Temperature Attribute", JsonQuoted(maxon::String()));
	graph.SetInput(shader, "Color", cinema::Vector(0.0));
	graph.SetInput(shader, "Absorption Color", cinema::Vector(0.0));
	graph.Link(NodeOutput { seen, "Value"_s }, shader, "Density") iferr_return;
	// The strength counts before the document's colour conversion, as a channel's brightness does (measured in a
	// Basic document: white at strength 0.3 added 0.073 = the sRGB decoding of 0.3, times t).
	graph.SetInput(shader, "Emission Color", materials.GetColors().Input(GetVectorParameter(environment, ENVIRONMENT_FOG, cinema::Vector(1.0)) * strength));
	graph.Link(NodeOutput { seen, "Value"_s }, shader, "Emission Strength") iferr_return;
	graph.SetInput(shader, "Blackbody Intensity", 0.0);
	if (!GetBoolParameter(environment, ENVIRONMENT_AFFECTBACKGROUND, true))
	{
		materials.Warn(FormatString("Environment \"@\": its fog's \"Affect Background\" off is not translated; the background is fogged as with it on.",
			environment->GetName()));
	}
	return NodeOutput { shader, "Volume"_s };
}

// Whether a Redshift light switched on (its green check) is among @p op, the objects after it and below them.
static maxon::Bool HasRedshiftLight(const cinema::BaseObject* op)
{
	for (; op; op = op->GetNext())
	{
		if (op->GetType() == Orslight && IsLightSwitchedOn(op))
			return true;
		if (HasRedshiftLight(op->GetDown()))
			return true;
	}
	return false;
}

// Camera rays see @p seen, every other ray @p lights (the Light Path node's "Is Camera Ray"); with @p rays (an Octane visible
// environment's "Reflections" and "Refractions", 0.4.0) glossy and transmission rays see @p seen as well.
static maxon::Result<NodeOutput> AddCameraSplit(NodeGraph& graph, const NodeOutput& seen, const NodeOutput& lights, const OctaneVisibleRays& rays = OctaneVisibleRays())
{
	iferr_scope;
	const maxon::Int path = graph.Add("ShaderNodeLightPath") iferr_return;
	const maxon::Int mix = graph.Add("ShaderNodeMixShader") iferr_return;
	NodeOutput factor { path, "Is Camera Ray"_s };
	const maxon::Char* const kinds[2] = { rays.glossy ? "Is Glossy Ray" : nullptr, rays.transmission ? "Is Transmission Ray" : nullptr };
	for (const maxon::Char* const kind : kinds)
	{
		if (!kind)
			continue;
		const maxon::Int either = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(either, "operation", "MAXIMUM"_s);
		graph.Link(factor, either, "Value") iferr_return;
		graph.Link(NodeOutput { path, maxon::String(kind) }, either, "Value_001") iferr_return;
		factor = NodeOutput { either, "Value"_s };
	}
	graph.Link(factor, mix, "Fac") iferr_return;
	graph.Link(lights, mix, maxon::Int(1)) iferr_return;
	graph.Link(seen, mix, maxon::Int(2)) iferr_return;
	return NodeOutput { mix, "Shader"_s };
}

// The world when Redshift dome lights fill one role or both (0.3.0): per role every dome that asks for it.
static maxon::Result<NodeOutput> AddDomeWorld(MaterialExporter& materials, NodeGraph& graph, const WorldPart& camera, const WorldPart& lighting,
	const maxon::Block<const WorldPart>& domes, const cinema::Vector& defaultColor, maxon::Float64 defaultStrength, maxon::String& read, maxon::Float64 lightMultiplier)
{
	iferr_scope;
	maxon::BaseArray<DomeLook> looks;
	maxon::BaseArray<maxon::Bool> looked;
	looks.Resize(domes.GetCount()) iferr_return;
	looked.Resize(domes.GetCount()) iferr_return;
	for (maxon::Bool& done : looked)
		done = false;
	maxon::Int path = NOTOK;
	const maxon::Bool bothDomes = camera.kind == WORLDPART::DOME && lighting.kind == WORLDPART::DOME;
	for (const WorldPart& part : domes)
	{
		if (camera.kind == WORLDPART::DOME && GetDomeRoles(part.object).camera)
			NameDomeCameraLimits(materials, part.object);
	}
	NodeOutput lights;
	if (lighting.kind == WORLDPART::DOME)
	{
		lights = AddDomeRole(materials, graph, domes, false, looks, looked, path, read, lightMultiplier) iferr_return;
	}
	else
	{
		lights = AddPart(materials, graph, lighting, defaultColor, defaultStrength, read) iferr_return;
	}
	// One sum for both when the camera sees every dome as it lights (the common case: every contribution 1).
	if (bothDomes && DomesSameForBoth(domes, materials.IsEevee()))
		return lights;
	NodeOutput seen;
	if (camera.kind == WORLDPART::DOME)
	{
		seen = AddDomeRole(materials, graph, domes, true, looks, looked, path, read, lightMultiplier) iferr_return;
	}
	else
	{
		seen = AddPart(materials, graph, camera, defaultColor, defaultStrength, read) iferr_return;
	}
	return AddCameraSplit(graph, seen, lights);
}

maxon::Bool IsSetUpForRedshift(const cinema::BaseDocument* doc)
{
	return doc && FindRedshiftRenderer(doc) && HasRedshiftLight(doc->GetFirstObject());
}

maxon::Result<void> ExportWorldItem(MaterialExporter& materials, const WorldPart& camera, const WorldPart& lighting, const WorldPart& fog,
	const maxon::Block<const WorldPart>& domes, const cinema::Vector& defaultColor, maxon::Float64 defaultStrength, maxon::String* images, maxon::Float64 lightMultiplier,
	maxon::Bool backgroundOnly)
{
	iferr_scope;

	SceneWriter& writer = materials.GetWriter();
	maxon::String read;
	NodeGraph graph;
	const maxon::Int output = graph.Add("ShaderNodeOutputWorld") iferr_return;
	NodeOutput surface;
	WorldVisibility visibility;
	// What the camera alone sees is one part with every other ray kind off (measured: exact, where a Light Path node lets a little
	// through). Domes and Octane's visible environment have rules of their own for the other rays: joined with black, as ever.
	// (Eevee's world has no ray visibility: joined with black too.)
	const maxon::Bool seenOnly = backgroundOnly && !materials.IsEevee() && camera.kind != WORLDPART::DOME && camera.kind != WORLDPART::OCTANE;
	if (seenOnly)
		visibility.diffuse = visibility.glossy = visibility.transmission = visibility.volumeScatter = false;
	if ((camera.kind == WORLDPART::DOME || lighting.kind == WORLDPART::DOME) && domes.GetCount() > 0)
	{
		surface = AddDomeWorld(materials, graph, camera, lighting, domes, defaultColor, defaultStrength, read, lightMultiplier) iferr_return;
		if (lighting.kind == WORLDPART::DOME && !materials.IsEevee())
			visibility = DomeVisibility(domes);
	}
	else if (!backgroundOnly && camera.kind == WORLDPART::NONE && lighting.kind == WORLDPART::NONE)
	{
		// (Set up for Octane, 0.4.0: Octane's default environment, a uniform white, unless the Render Settings' world is set.)
		// No environment for either role: the Render Settings' world (a colour parameter, read as any). A scene set up
		// for Redshift is black there, as Redshift renders it (measured on a scene of its own: Redshift's
		// background 0 where the default world gave 0.0039 and lit the scene), while the
		// Render Settings' world is untouched; one set there counts. Set up for Redshift: Redshift's renderer in the
		// render data and a Redshift light switched on (the renderer alone does not tell: every new document of Cinema
		// 4D 2027 holds it, measured).
		const maxon::Bool untouched = defaultColor == RENDER_SETTINGS_WORLD_COLOR && defaultStrength == 1.0;
		if (untouched && IsSetUpForRedshift(materials.GetDocument()))
		{
			writer.Warn("The scene is set up for Redshift and has no environment: its world is black, as Redshift renders it (a world colour set in the Render Settings is used instead)."_s);
			surface = AddBackground(graph, cinema::Vector(0.0), 0.0) iferr_return;
		}
		else if (untouched && IsSetUpForOctane(materials.GetDocument()))
		{
			writer.Warn("The scene is set up for Octane and has no environment: its world is Octane's default, a uniform white, as Octane renders it (a world colour set in the Render Settings is used instead)."_s);
			surface = AddBackground(graph, materials.GetColors().FromRec709(OCTANE_DEFAULT_WORLD_COLOR), 1.0) iferr_return;
		}
		else
		{
			surface = AddBackground(graph, materials.GetColors().Input(defaultColor), defaultStrength) iferr_return;
		}
	}
	else if (seenOnly || camera.object == lighting.object)
	{
		surface = AddPart(materials, graph, camera, defaultColor, defaultStrength, read) iferr_return;
	}
	else
	{
		// Two environments: the camera's for camera rays, the other one for every other ray. In a scene set up for Octane a role
		// nothing fills is Octane's default white (an Octane visible environment without a primary one: 0.4.0), else black.
		const maxon::Bool octaneDefault = !backgroundOnly && defaultColor == RENDER_SETTINGS_WORLD_COLOR && defaultStrength == 1.0 && !IsSetUpForRedshift(materials.GetDocument()) &&
			IsSetUpForOctane(materials.GetDocument());
		const auto part = [&](const WorldPart& one) -> maxon::Result<NodeOutput>
		{
			if (one.kind == WORLDPART::NONE && octaneDefault)
				return AddBackground(graph, materials.GetColors().FromRec709(OCTANE_DEFAULT_WORLD_COLOR), 1.0);
			return AddPart(materials, graph, one, defaultColor, defaultStrength, read);
		};
		const NodeOutput seen = part(camera) iferr_return;
		const NodeOutput lights = part(lighting) iferr_return;
		surface = AddCameraSplit(graph, seen, lights, camera.kind == WORLDPART::OCTANE ? GetOctaneVisibleRays(camera.object) : OctaneVisibleRays()) iferr_return;
	}
	graph.Link(surface, output, "Surface") iferr_return;
	if (fog.kind == WORLDPART::ENVIRONMENT && fog.object)
	{
		const NodeOutput volume = AddWorldFog(materials, graph, fog.object) iferr_return;
		graph.Link(volume, output, "Volume") iferr_return;
	}
	else if (fog.kind == WORLDPART::FOG && fog.object && !materials.IsEevee())
	{
		const NodeOutput volume = AddEnvironmentFog(materials, graph, fog.object) iferr_return;
		graph.Link(volume, output, "Volume") iferr_return;
	}

	JsonWriter& json = writer.BeginItem("world", "world"_s);
	graph.Write(json);
	if (!visibility.diffuse || !visibility.glossy || !visibility.transmission || !visibility.volumeScatter)
	{
		// Cycles' ray visibility of the world (protocol.md, `world`): only when a ray kind is off, so that every other world
		// is written as before.
		json.BeginObject("visibility");
		json.Bool("diffuse", visibility.diffuse);
		json.Bool("glossy", visibility.glossy);
		json.Bool("transmission", visibility.transmission);
		if (!visibility.volumeScatter)
			json.Bool("volume_scatter", false);
		json.EndObject();
	}
	writer.EndItem();
	if (images)
		*images = read;
	return maxon::OK;
}

maxon::Result<void> ExportEnvironmentItem(MaterialExporter& materials, const cinema::BaseObject* environment, const cinema::Matrix& mg, const maxon::String& id,
	const LightLinking& linking, const cinema::Vector& defaultColor, maxon::Float64 defaultStrength, maxon::String& images)
{
	iferr_scope;
	SceneWriter& writer = materials.GetWriter();
	images = maxon::String();
	NodeGraph graph;
	const maxon::Int output = graph.Add("ShaderNodeOutputWorld") iferr_return;
	const NodeOutput surface = AddEnvironment(materials, graph, environment, mg, defaultColor, defaultStrength, images) iferr_return;
	graph.Link(surface, output, "Surface") iferr_return;

	JsonWriter& json = writer.BeginItem("environment", id);
	json.String("name", environment->GetName());
	graph.Write(json);
	WriteLinking(json, &linking);
	if (materials.IsEevee())
	{
		json.Bool("apart", true);
	}
	else if (GetIntParameter(environment, CYCLESENV_LINKING_HDRI, CYCLESENV_LINKING_HDRI_PIECES) == CYCLESENV_LINKING_HDRI_PIECES)
	{
		const maxon::Int32 type = GetIntParameter(environment, CYCLESENV_TYPE, CYCLESENV_TYPE_SKY);
		const maxon::String projection = HdriOption(environment, CYCLESENV_HDRI_PROJECTION) iferr_return;
		if (type == CYCLESENV_TYPE_HDRI && images.IsPopulated() && (projection.IsEmpty() || projection == "EQUIRECTANGULAR"_s))
		{
			json.String("image", images);
			json.Int("pieces", maxon::ClampValue(GetIntParameter(environment, CYCLESENV_LINKING_PIECES, ENVIRONMENT_DEFAULT_PIECES), ENVIRONMENT_MINIMUM_PIECES, ENVIRONMENT_MAXIMUM_PIECES));
		}
		else if (type == CYCLESENV_TYPE_HDRI && images.IsPopulated())
		{
			writer.Warn(FormatString("Environment \"@\": a Mirror Ball HDRI is not cut into pieces; it is lit whole, and small bright lights in it are noisy.", environment->GetName()));
		}
		else if (type == CYCLESENV_TYPE_MATERIAL)
		{
			writer.Warn(FormatString("Environment \"@\": a world material is not cut into pieces; it is lit whole, and small bright lights in it are noisy.", environment->GetName()));
		}
	}
	writer.EndItem();
	return maxon::OK;
}

} // namespace cyclesrender
