// SPDX-License-Identifier: Apache-2.0
// What of Cycles 4D a scene holds, named (cycles4d_notes.h). Reading order: the helpers, an object and its tags, then the lines.
// What each line says renders instead was measured in c4dpy 2027 with INSYDIUM Fused 2025.4.2 (Cycles 4D build 563) and Cycles
// Render (internal/y0; docs/reference/c4d-sdk.md, "Cycles 4D").

#include "c4d.h"
#include "ttexture.h"

#include "../sdk_compat.h"
#include "cycles4d_ids.h"
#include "cycles4d_notes.h"

namespace cyclesrender
{

namespace
{

maxon::Result<void> AddName(maxon::BaseArray<maxon::String>& names, const maxon::String& name)
{
	iferr_scope;
	if (!names.Contains(name))
	{
		names.Append(name) iferr_return;
	}
	return maxon::OK;
}

// "\"a\"", "\"a\" and \"b\"", "\"a\", \"b\", \"c\" and 4 more".
maxon::String Quoted(const maxon::BaseArray<maxon::String>& names)
{
	const maxon::Int shown = maxon::Min(names.GetCount(), maxon::Int(3));
	maxon::String text;
	for (maxon::Int i = 0; i < shown; ++i)
	{
		if (i > 0)
			text += (i == shown - 1 && names.GetCount() == shown) ? " and "_s : ", "_s;
		text += "\""_s + names[i] + "\""_s;
	}
	if (names.GetCount() > shown)
		text += FormatString(" and @ more", names.GetCount() - shown);
	return text;
}

// The singular or the plural word, by how many names there are.
maxon::String One(const maxon::BaseArray<maxon::String>& names, const maxon::Char* single, const maxon::Char* plural)
{
	return maxon::String(names.GetCount() == 1 ? single : plural);
}

maxon::Bool IsCycles4DMaterial(maxon::Int32 type)
{
	return type == CYCLES4D_OBJECT_MATERIAL || type == CYCLES4D_BACKGROUND_MATERIAL || type == CYCLES4D_LIGHT_MATERIAL;
}

// Cycles 4D's video post in the render data of @p doc, switched on; nullptr without one.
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

} // namespace

maxon::Result<void> Cycles4DNotes::Note(const cinema::BaseObject* op)
{
	iferr_scope;
	if (!op)
		return maxon::OK;
	// Cycles 4D's objects are generators: switched off (the green check) they make nothing, so nothing of them is missing.
	if (op->GetDeformMode())
	{
		switch (op->GetType())
		{
			case CYCLES4D_SOFTBOX: AddName(_softBoxes, op->GetName()) iferr_return; break;
			case CYCLES4D_RINGLIGHT: AddName(_ringLights, op->GetName()) iferr_return; break;
			case CYCLES4D_SPOTLIGHT: AddName(_spotLights, op->GetName()) iferr_return; break;
			case CYCLES4D_SKY: AddName(_skies, op->GetName()) iferr_return; break;
			case CYCLES4D_ENVIRONMENT: AddName(_environments, op->GetName()) iferr_return; break;
			case CYCLES4D_VOLUME: AddName(_volumes, op->GetName()) iferr_return; break;
			default: break;
		}
	}
	for (const cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
	{
		switch (tag->GetType())
		{
			case CYCLES4D_OBJECT_TAG: AddName(_objectTags, op->GetName()) iferr_return; break;
			case CYCLES4D_LIGHT_TAG: AddName(_lightTags, op->GetName()) iferr_return; break;
			case CYCLES4D_CURVE_TAG: AddName(_curveTags, op->GetName()) iferr_return; break;
			case CYCLES4D_ATTRIBUTE_TAG: AddName(_attributeTags, op->GetName()) iferr_return; break;
			default: break;
		}
		const cinema::BaseMaterial* const material = tag->IsInstanceOf(Ttexture) ? static_cast<const cinema::TextureTag*>(tag)->GetMaterial() : nullptr;
		if (material && IsCycles4DMaterial(material->GetType()))
		{
			AddName(_materials, material->GetName()) iferr_return;
		}
	}
	return maxon::OK;
}

maxon::Result<void> Cycles4DNotes::Append(const cinema::BaseDocument* doc, const cinema::BaseObject* camera, maxon::BaseArray<maxon::String>& notes) const
{
	iferr_scope;
	// The light objects: a box (ring, spot) of splines and Loft objects in its cache, whose screen Cycles 4D makes glow; here the
	// cache renders as a surface in the default grey and lights nothing (measured: a card under a soft box rendered by the world
	// alone).
	const auto lights = [&notes](const maxon::BaseArray<maxon::String>& names, const maxon::Char* single, const maxon::Char* plural) -> maxon::Result<void>
	{
		iferr_scope;
		if (names.IsEmpty())
			return maxon::OK;
		notes.Append(FormatString("Cycles 4D: the @ @ @ not translated as @: @ the mesh in @ cache and @ nothing.", One(names, single, plural), Quoted(names),
			One(names, "is", "are"), One(names, "a light", "lights"), One(names, "it renders as", "they render as"), One(names, "its", "their"),
			One(names, "lights", "light"))) iferr_return;
		return maxon::OK;
	};
	lights(_softBoxes, "soft box", "soft boxes") iferr_return;
	lights(_ringLights, "ring light", "ring lights") iferr_return;
	lights(_spotLights, "spot light", "spot lights") iferr_return;
	// A cySky's cache is an empty Null: nothing of it renders, and the world is what it would be without it. A cyEnvironment's
	// cache holds a Sky object, which the walk takes as the world, without a material (measured: the listing's "sky" item).
	if (_skies.IsPopulated())
	{
		notes.Append(FormatString("Cycles 4D: the @ @ @ not translated: @ Background Material does not become the world (Cycles 4D renders a sky without "
			"one black).", One(_skies, "sky", "skies"), Quoted(_skies), One(_skies, "is", "are"), One(_skies, "its", "their"))) iferr_return;
	}
	if (_environments.IsPopulated())
	{
		notes.Append(FormatString("Cycles 4D: the @ @ @ not translated: @ Background Material does not become the world; the Sky object in @ cache is the "
			"world, as a Sky without a material.", One(_environments, "environment", "environments"), Quoted(_environments), One(_environments, "is", "are"),
			One(_environments, "its", "their"), One(_environments, "its", "their"))) iferr_return;
	}
	if (_volumes.IsPopulated())
	{
		notes.Append(FormatString("Cycles 4D: the @ @ @ not translated: what @ renders as a surface.", One(_volumes, "volume", "volumes"), Quoted(_volumes),
			One(_volumes, "is", "are"), One(_volumes, "its cache holds", "their caches hold"))) iferr_return;
	}
	if (_objectTags.IsPopulated())
	{
		notes.Append(FormatString("Cycles 4D: the object @ (cyObject) on @ @ not translated: @ visibility, shadow catcher, subdivision and motion blur do nothing here.",
			One(_objectTags, "tag", "tags"), Quoted(_objectTags), One(_objectTags, "is", "are"), One(_objectTags, "its", "their"))) iferr_return;
	}
	if (_lightTags.IsPopulated())
	{
		notes.Append(FormatString("Cycles 4D: the light @ (cyLight) on @ @ not translated: @ as Cinema 4D's own @ (Cycles 4D renders @ otherwise).",
			One(_lightTags, "tag", "tags"), Quoted(_lightTags), One(_lightTags, "is", "are"), One(_lightTags, "the light renders", "the lights render"),
			One(_lightTags, "light", "lights"), One(_lightTags, "it", "them"))) iferr_return;
	}
	if (_curveTags.IsPopulated())
	{
		notes.Append(FormatString("Cycles 4D: the curve @ (cyCurve) on @ @ not translated: @ thickness does nothing here.", One(_curveTags, "tag", "tags"),
			Quoted(_curveTags), One(_curveTags, "is", "are"), One(_curveTags, "its", "their"))) iferr_return;
	}
	if (_attributeTags.IsPopulated())
	{
		notes.Append(FormatString("Cycles 4D: the attribute @ (cyAttribute) on @ @ not translated: no material reads @ attributes.", One(_attributeTags, "tag", "tags"),
			Quoted(_attributeTags), One(_attributeTags, "is", "are"), One(_attributeTags, "its", "their"))) iferr_return;
	}
	if (_materials.IsPopulated())
	{
		notes.Append(FormatString("Cycles 4D: the @ @ @ not translated: a Cycles 4D material keeps its node graph in data of Cycles 4D's own that no public "
			"interface reads; the console's line for each material says what stands in.", One(_materials, "material", "materials"), Quoted(_materials),
			One(_materials, "is", "are"))) iferr_return;
	}
	// The camera tag on the camera the render looks through (a tag on another camera changes nothing).
	if (camera && camera->GetTag(CYCLES4D_CAMERA_TAG))
	{
		notes.Append(FormatString("Cycles 4D: the camera tag (cyCamera) on \"@\", the render camera, is not translated: its exposure, depth of field, motion "
			"blur and effects do nothing here.", camera->GetName())) iferr_return;
	}
	if (FindCycles4DRenderer(doc))
	{
		notes.Append("Cycles 4D: the render settings hold Cycles 4D's (samples, bounces, exposure, motion blur, transparent background); they are not "
			"translated: Cycles Render's own are used."_s) iferr_return;
	}
	return maxon::OK;
}

} // namespace cyclesrender
