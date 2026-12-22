// SPDX-License-Identifier: Apache-2.0
// Cycles 4D's lights and world in Blender's terms (cycles4d_lights.h). Reading order: the scene, colours, the light objects, Cinema
// 4D's lights in a Cycles 4D scene, the world. The numbers are the measurements of docs/reference/c4d-sdk.md, "Cycles 4D".

#include "c4d.h"
#include "olight.h"

#include "../sdk_compat.h"
#include "cycles4d_ids.h"
#include "cycles4d_lights.h"
#include "parameters.h"

namespace cyclesrender
{

const cinema::BaseVideoPost* FindCycles4DRenderer(const cinema::BaseDocument* doc)
{
	const cinema::RenderData* const renderData = doc ? doc->GetActiveRenderData() : nullptr;
	for (const cinema::BaseVideoPost* post = renderData ? FirstVideoPost(renderData) : nullptr; post; post = post->GetNext())
	{
		if (post->GetType() == CYCLES4D_RENDERER)
			return post->GetBit(BIT_VPDISABLED) ? nullptr : post;
	}
	return nullptr;
}

maxon::Bool IsSetUpForCycles4D(const cinema::BaseDocument* doc)
{
	return FindCycles4DRenderer(doc) != nullptr;
}

cinema::Vector Cycles4DColor(const DocumentColors& colors, const cinema::Vector& color)
{
	return colors.FromRec709(cinema::Vector(SrgbToLinear(color.x), SrgbToLinear(color.y), SrgbToLinear(color.z)));
}

maxon::Bool IsCycles4DLightObject(const cinema::BaseObject* op)
{
	if (!op || !op->GetDeformMode())
		return false;
	const maxon::Int32 type = op->GetType();
	return type == CYCLES4D_SOFTBOX || type == CYCLES4D_RINGLIGHT || type == CYCLES4D_SPOTLIGHT;
}

maxon::Bool IsCycles4DLightScreen(const cinema::BaseObject* mesh)
{
	if (!mesh)
		return false;
	const maxon::String name = mesh->GetName();
	return name == "__loftscreen__"_s || name == "__extrlight__"_s;
}

cinema::Vector Cycles4DLightRadiance(const cinema::BaseObject* light, const DocumentColors& colors, maxon::Float64 multiplier)
{
	const maxon::Bool ring = light->GetType() == CYCLES4D_RINGLIGHT;
	const maxon::Float64 strength = GetFloatParameter(light, ring ? CYCLES4D_RING_STRENGTH : CYCLES4D_SOFTBOX_STRENGTH, 1.0);
	const cinema::Vector color = GetVectorParameter(light, ring ? CYCLES4D_RING_COLOR : CYCLES4D_SOFTBOX_COLOR, cinema::Vector(1.0));
	return Cycles4DColor(colors, color) * maxon::Max(strength * multiplier, 0.0);
}

// What of the standard light @p light, rendered as @p kind by Cycles 4D's rule, is approximated or left out, named as
// light_export.cpp names it for the same light by Cinema 4D's rule. (A cyLight tag, @p tagged, chooses the type itself.)
static void NameSceneLightLimits(const cinema::BaseObject* light, BLENDERLIGHT kind, maxon::Bool tagged, SceneWriter& writer)
{
	if (GetBoolParameter(light, LIGHT_PHOTOMETRIC_UNITS, false))
		writer.Warn(FormatString("Light \"@\": its Photometric Intensity is not translated in a scene set up for Cycles 4D; its Intensity alone counts.", light->GetName()));
	if (!tagged)
	{
		switch (GetIntParameter(light, LIGHT_TYPE, LIGHT_TYPE_OMNI))
		{
			case LIGHT_TYPE_OMNI:
			case LIGHT_TYPE_SPOT:
			case LIGHT_TYPE_DISTANT:
			case LIGHT_TYPE_AREA:
				break;
			case LIGHT_TYPE_SPOTRECT:
				writer.Warn(FormatString("Light \"@\": a square spot is rendered as a round spot.", light->GetName()));
				break;
			case LIGHT_TYPE_PARALLEL:
			case LIGHT_TYPE_PARSPOT:
			case LIGHT_TYPE_PARSPOTRECT:
				writer.Warn(FormatString("Light \"@\": parallel lights are rendered as an infinite light, without their origin plane or spot shape.", light->GetName()));
				break;
			default:
				writer.Warn(FormatString("Light \"@\": this light type is not supported yet and is rendered as an omni light.", light->GetName()));
				break;
		}
	}
	if (kind == BLENDERLIGHT::AREA)
	{
		// (A sphere renders as the square in Cycles 4D too, measured.)
		const maxon::Int32 shape = GetIntParameter(light, LIGHT_AREADETAILS_SHAPE, LIGHT_AREADETAILS_SHAPE_RECTANGLE);
		if (shape != LIGHT_AREADETAILS_SHAPE_RECTANGLE && shape != LIGHT_AREADETAILS_SHAPE_DISC && shape != LIGHT_AREADETAILS_SHAPE_SPHERE)
			writer.Warn(FormatString("Light \"@\": this area shape is rendered as a rectangle.", light->GetName()));
	}
	if (kind == BLENDERLIGHT::SPOT && GetFloatParameter(light, LIGHT_DETAILS_INNERANGLE, 0.0) > 0.0 && !GetBoolParameter(light, LIGHT_DETAILS_INNERCONE, true))
		writer.Warn(FormatString("Light \"@\": \"Use Inner\" switched off is not translated; the spot is evenly bright up to its Inner Angle.", light->GetName()));
}

maxon::Bool TranslateCycles4DSceneLight(const cinema::BaseObject* light, const Coords& coords, const DocumentColors& colors, maxon::Float64 multiplier,
	BlenderLight& out, SceneWriter* writer)
{
	if (GetBoolParameter(light, LIGHT_NOLIGHTRADIATION, false))
		return false;
	if (GetBoolParameter(light, LIGHT_DETAILS_AMBIENT, false))
	{
		if (writer)
			writer->Warn(FormatString("Light \"@\": ambient illumination has no counterpart in Blender; the light is skipped.", light->GetName()));
		return false;
	}
	const maxon::Float64 intensity = GetFloatParameter(light, LIGHT_BRIGHTNESS, 1.0);
	if (writer && intensity < 0.0)
		writer->Warn(FormatString("Light \"@\": a negative Intensity (a light that darkens) is not translated; the light is left out.", light->GetName()));
	const maxon::Float64 brightness = intensity * multiplier;
	if (brightness <= 0.0)
		return false;
	const cinema::BaseTag* const tag = light->GetTag(CYCLES4D_LIGHT_TAG);

	// The type: the cyLight tag's (a new tag's is a point light, measured: an area light, a spot and an infinite light with a
	// default tag light the card as the omni does), else the light's own.
	const maxon::Int32 c4dType = GetIntParameter(light, LIGHT_TYPE, LIGHT_TYPE_OMNI);
	BLENDERLIGHT kind = BLENDERLIGHT::POINT;
	if (tag)
	{
		static const BLENDERLIGHT TAG_TYPES[] = { BLENDERLIGHT::POINT, BLENDERLIGHT::SPOT, BLENDERLIGHT::AREA, BLENDERLIGHT::SUN };
		kind = TAG_TYPES[maxon::ClampValue(GetIntParameter(tag, CYCLES4D_LIGHTTAG_TYPE, 0), maxon::Int32(0), maxon::Int32(3))];
	}
	else if (c4dType == LIGHT_TYPE_SPOT || c4dType == LIGHT_TYPE_SPOTRECT)
	{
		kind = BLENDERLIGHT::SPOT;
	}
	else if (c4dType == LIGHT_TYPE_DISTANT || c4dType == LIGHT_TYPE_PARALLEL || c4dType == LIGHT_TYPE_PARSPOT || c4dType == LIGHT_TYPE_PARSPOTRECT)
	{
		kind = BLENDERLIGHT::SUN;
	}
	else if (c4dType == LIGHT_TYPE_AREA)
	{
		kind = BLENDERLIGHT::AREA;
	}
	if (writer)
		NameSceneLightLimits(light, kind, tag != nullptr, *writer);

	// Power: brightness x the tag's multiplier (100 without a tag) in Blender's watts, a sun's in W/m2 (measured: the card at 800
	// units 0.00842 where a point light of 100 W gives 0.00847, a sun with the multiplier 1 within 2 % of 1 W/m2; brightness 2 and
	// a multiplier of 50 exactly twice and half).
	const maxon::Float64 strength = tag ? GetFloatParameter(tag, CYCLES4D_LIGHTTAG_MULTIPLIER, 100.0) : 100.0;
	out.type = kind;
	out.energy = brightness * maxon::Max(strength, 0.0);
	// The colour: the tag's in place of the light's (measured: a white light with a tag of (1, 0.5, 0.25) renders that colour once).
	out.color = Cycles4DColor(colors, tag ? GetVectorParameter(tag, CYCLES4D_LIGHTTAG_COLOR, cinema::Vector(1.0)) : GetVectorParameter(light, LIGHT_COLOR,
		cinema::Vector(1.0)));
	out.falloff = LIGHTFALLOFF::PHYSICAL;
	out.useShadow = tag ? GetBoolParameter(tag, CYCLES4D_LIGHTTAG_SHADOW, true) : true;
	const maxon::Float64 radius = coords.Length(tag ? GetFloatParameter(tag, CYCLES4D_LIGHTTAG_SIZE, 0.1) : 0.1);
	switch (kind)
	{
		case BLENDERLIGHT::POINT:
			out.radius = radius;
			break;
		case BLENDERLIGHT::SPOT:
		{
			const maxon::Float64 outer = maxon::ClampValue(GetFloatParameter(light, LIGHT_DETAILS_OUTERANGLE, maxon::PI / 6.0), maxon::PI / 180.0, maxon::PI);
			out.radius = radius;
			out.spotSize = outer;
			out.spotBlend = SpotBlendFor(GetFloatParameter(light, LIGHT_DETAILS_INNERANGLE, 0.0), outer);
			break;
		}
		case BLENDERLIGHT::AREA:
		{
			// Its own size, also under a tag (measured: the tag's Size changes an area light nothing); a disc a disk, every other
			// shape a rectangle (measured: the sphere renders as the square).
			out.size = coords.Length(GetFloatParameter(light, LIGHT_AREADETAILS_SIZEX, 200.0));
			out.sizeY = coords.Length(GetFloatParameter(light, LIGHT_AREADETAILS_SIZEY, 200.0));
			out.shape = GetIntParameter(light, LIGHT_AREADETAILS_SHAPE, LIGHT_AREADETAILS_SHAPE_RECTANGLE) == LIGHT_AREADETAILS_SHAPE_DISC ? BLENDERAREA::DISK
				: BLENDERAREA::RECTANGLE;
			// Blender 5's area light of the same power is 4 / pi as bright as Cycles 4D's (Blender 2.90's), measured: 1.273 at 200
			// and 400 units, square and disc alike.
			out.energy *= maxon::PI * 0.25;
			break;
		}
		case BLENDERLIGHT::SUN:
			out.angle = 0.0;
			break;
	}
	if (tag)
	{
		out.rayVisibility = true;
		out.visibleCamera = false;
		out.visibleDiffuse = GetBoolParameter(tag, CYCLES4D_LIGHTTAG_DIFFUSE, true);
		out.visibleGlossy = GetBoolParameter(tag, CYCLES4D_LIGHTTAG_GLOSSY, true);
		out.visibleTransmission = GetBoolParameter(tag, CYCLES4D_LIGHTTAG_TRANSMISSION, true);
		out.visibleVolumeScatter = GetBoolParameter(tag, CYCLES4D_LIGHTTAG_VOLUME, true);
		const cinema::GeData material = GetParameterData(tag, CYCLES4D_LIGHTTAG_MATERIAL);
		if (writer && material.GetType() == cinema::DA_ALIASLINK && material.GetLink(light->GetDocument()))
		{
			writer->Warn(FormatString("Cycles 4D: the Light Material in the cyLight tag of \"@\" is not read (its node graph is Cycles 4D's own); the light has "
				"its tag's colour and strength.", light->GetName()));
		}
	}
	return true;
}

maxon::Result<NodeOutput> AddCycles4DWorld(MaterialExporter& materials, NodeGraph& graph, const cinema::BaseObject* sky, cinema::BaseMaterial* material)
{
	iferr_scope;
	const maxon::Int background = graph.Add("ShaderNodeBackground") iferr_return;
	if (!material || material->GetType() != CYCLES4D_BACKGROUND_MATERIAL)
	{
		// A sky without a Background Material renders black in Cycles 4D (measured: the card under it 0).
		if (material)
		{
			materials.GetWriter().Warn(FormatString("Cycles 4D: the sky \"@\": its material \"@\" is no Background Material and is not used; the world is black.",
				sky->GetName(), material->GetName()));
		}
		graph.SetInput(background, "Color", cinema::Vector(0.0));
		graph.SetInput(background, "Strength", 0.0);
		return NodeOutput { background, "Background"_s };
	}
	if (!GetBoolParameter(sky, CYCLES4D_SKY_VISIBLE_DIFFUSE, true) || !GetBoolParameter(sky, CYCLES4D_SKY_VISIBLE_GLOSSY, true) ||
		!GetBoolParameter(sky, CYCLES4D_SKY_VISIBLE_TRANSMISSION, true))
	{
		materials.GetWriter().Warn(FormatString("Cycles 4D: the sky \"@\": its Ray Visibility for diffuse, glossy and transmission rays is not translated; it lights "
			"every surface.", sky->GetName()));
	}
	const cinema::Vector average = material->GetAverageColor();
	const cinema::Vector color = Cycles4DColor(materials.GetColors(), average);
	graph.SetInput(background, "Color", color);
	graph.SetInput(background, "Strength", 1.0);
	materials.GetWriter().Warn(FormatString("Cycles 4D: the sky \"@\": its Background Material \"@\" is not read (its node graph is Cycles 4D's own, which no "
		"public interface reads); the world is a uniform colour of its average colour (@, @, @).", sky->GetName(), material->GetName(),
		maxon::String::FloatToString(average.x, -1, 3), maxon::String::FloatToString(average.y, -1, 3), maxon::String::FloatToString(average.z, -1, 3)));
	return NodeOutput { background, "Background"_s };
}

} // namespace cyclesrender
