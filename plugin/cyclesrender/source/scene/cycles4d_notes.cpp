// SPDX-License-Identifier: Apache-2.0
// What of Cycles 4D a scene holds, named (cycles4d_notes.h). Reading order: the helpers, an object and its tags, then the lines.
// What each line says renders instead was measured in c4dpy 2027 with INSYDIUM Fused 2025.4.2 (Cycles 4D build 563) and Cycles
// Render (docs/reference/c4d-sdk.md, "Cycles 4D").

#include "c4d.h"
#include "olight.h"
#include "tcycleslight.h"
#include "ttexture.h"

#include "../lights/light_tag.h"
#include "../sdk_compat.h"
#include "cycles4d_ids.h"
#include "cycles4d_lights.h"
#include "cycles4d_notes.h"
#include "light_export.h"
#include "octane_light.h"
#include "parameters.h"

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

// One of Cinema 4D's own lights that a scene set up for Cycles 4D renders by Cycles 4D's rule (light_export.cpp, ExportLight):
// switched on, not Octane's, and without a Cycles Light tag whose Light tab is on (that wins).
maxon::Bool IsCycles4DRuleLight(const cinema::BaseObject* op)
{
	if (op->GetType() != Olight || !IsLightSwitchedOn(op) || IsOctaneLight(op) || FindOctaneDaylightTag(op))
		return false;
	const cinema::BaseTag* const tag = FindLightTag(op);
	return !tag || !GetBoolParameter(tag, CYCLESLIGHTTAG_LIGHT_ENABLE, false);
}

// What of the cyCamera tag @p tag has no counterpart and is switched on, in words.
maxon::Result<maxon::BaseArray<maxon::String>> UntranslatedCameraSettings(const cinema::BaseTag* tag)
{
	iferr_scope;
	maxon::BaseArray<maxon::String> found;
	if (GetIntParameter(tag, CYCLES4D_CAMERATAG_TYPE, 0) != 0)
	{
		found.Append("its camera type (the camera's own projection is used)"_s) iferr_return;
	}
	if (GetBoolParameter(tag, CYCLES4D_CAMERATAG_DOF, true) && GetIntParameter(tag, CYCLES4D_CAMERATAG_APERTURE, 0) == 1 &&
		GetFloatParameter(tag, CYCLES4D_CAMERATAG_SIZE, 0.0) > 0.0)
	{
		found.Append("its F-Stop aperture renders as a lens of that f-number (Cycles 4D's own renders one blur whatever the value)"_s) iferr_return;
	}
	static const struct { maxon::Int32 id; const maxon::Char* name; } EFFECTS[] = {
		{ CYCLES4D_CAMERATAG_MOTION_BLUR, "motion blur" }, { CYCLES4D_CAMERATAG_BLOOM, "bloom" }, { CYCLES4D_CAMERATAG_GLARE, "glare" },
		{ CYCLES4D_CAMERATAG_VIGNETTE, "vignette" }, { CYCLES4D_CAMERATAG_FILMIC, "Filmic Filter" }, { CYCLES4D_CAMERATAG_ABERRATION, "chromatic aberration" } };
	for (const auto& effect : EFFECTS)
	{
		if (GetBoolParameter(tag, effect.id, false))
		{
			found.Append(FormatString("its @ (not translated)", effect.name)) iferr_return;
		}
	}
	return found;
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
	if (IsCycles4DRuleLight(op))
	{
		AddName(_c4dLights, op->GetName()) iferr_return;
	}
	for (const cinema::BaseTag* tag = op->GetFirstTag(); tag; tag = tag->GetNext())
	{
		switch (tag->GetType())
		{
			case CYCLES4D_OBJECT_TAG:
				AddName(_objectTags, op->GetName()) iferr_return;
				if (GetIntParameter(tag, CYCLES4D_OBJECTTAG_SUBDIVISION, 0) != 0 || GetBoolParameter(tag, CYCLES4D_OBJECTTAG_MOTION_BLUR, false) ||
					GetIntParameter(tag, CYCLES4D_OBJECTTAG_ID, 0) != 0)
				{
					AddName(_objectTagsExtra, op->GetName()) iferr_return;
				}
				break;
			case CYCLES4D_LIGHT_TAG: AddName(op->GetType() == Olight ? _lightTags : _lightTagsUnused, op->GetName()) iferr_return; break;
			case CYCLES4D_CURVE_TAG: AddName(_curveTags, op->GetName()) iferr_return; break;
			case CYCLES4D_ATTRIBUTE_TAG: AddName(_attributeTags, op->GetName()) iferr_return; break;
			default: break;
		}
		const cinema::BaseMaterial* const material = tag->IsInstanceOf(Ttexture) ? static_cast<const cinema::TextureTag*>(tag)->GetMaterial() : nullptr;
		if (material && IsCycles4DMaterial(material->GetType()) && material->GetType() != CYCLES4D_BACKGROUND_MATERIAL)
		{
			// The screen of a light object (in its cache) emits with "Lights and World" on, whatever it wears (cycles4d_lights.h).
			AddName(IsCycles4DLightScreen(op) ? _screenMaterials : _materials, material->GetName()) iferr_return;
		}
	}
	return maxon::OK;
}

maxon::Result<void> Cycles4DNotes::Append(const cinema::BaseDocument* doc, const cinema::BaseObject* camera, maxon::Bool lights, maxon::Bool tags,
	maxon::BaseArray<maxon::String>& notes) const
{
	iferr_scope;
	const maxon::Bool scene = IsSetUpForCycles4D(doc);
	// The light objects: a box (ring, spot) of splines and Loft objects in its cache, whose screen Cycles 4D makes glow. Translated
	// with "Lights and World": the screen emits (cycles4d_lights.h); the spot light, which Cycles 4D itself renders no light from,
	// emits too (on purpose: docs/reference/c4d-sdk.md, "Cycles 4D"), and is said. Off: the cache renders as a surface in the default grey and lights nothing.
	const auto untranslated = [&notes](const maxon::BaseArray<maxon::String>& names, const maxon::Char* single, const maxon::Char* plural) -> maxon::Result<void>
	{
		iferr_scope;
		if (names.IsEmpty())
			return maxon::OK;
		notes.Append(FormatString("Cycles 4D: the @ @ @ not translated as @ (\"Lights and World\" is off in the Render Settings): @ the mesh in @ cache and @ "
			"nothing.", One(names, single, plural), Quoted(names), One(names, "is", "are"), One(names, "a light", "lights"),
			One(names, "it renders as", "they render as"), One(names, "its", "their"), One(names, "lights", "light"))) iferr_return;
		return maxon::OK;
	};
	if (!lights)
	{
		untranslated(_softBoxes, "soft box", "soft boxes") iferr_return;
		untranslated(_ringLights, "ring light", "ring lights") iferr_return;
		untranslated(_spotLights, "spot light", "spot lights") iferr_return;
	}
	else if (_spotLights.IsPopulated())
	{
		notes.Append(FormatString("Cycles 4D: the spot @ @ @ the scene here (@ disc emits @ Strength x Color in @ housing and barn doors); Cycles 4D itself "
			"renders no light from this object.", One(_spotLights, "light", "lights"), Quoted(_spotLights), One(_spotLights, "lights", "light"),
			One(_spotLights, "its", "their"), One(_spotLights, "its", "their"), One(_spotLights, "its", "their"))) iferr_return;
	}
	// A cySky's cache is an empty Null, a cyEnvironment's holds a Sky object. With "Lights and World" both are the world
	// (cycles4d_lights.h, AddCycles4DWorld, which names a Background Material it cannot read); off, as before.
	if (!lights && _skies.IsPopulated())
	{
		notes.Append(FormatString("Cycles 4D: the @ @ @ not translated (\"Lights and World\" is off): @ Background Material does not become the world (Cycles 4D "
			"renders a sky without one black).", One(_skies, "sky", "skies"), Quoted(_skies), One(_skies, "is", "are"), One(_skies, "its", "their"))) iferr_return;
	}
	if (!lights && _environments.IsPopulated())
	{
		notes.Append(FormatString("Cycles 4D: the @ @ @ not translated (\"Lights and World\" is off): @ Background Material does not become the world; the Sky "
			"object in @ cache is the world, as a Sky without a material.", One(_environments, "environment", "environments"), Quoted(_environments),
			One(_environments, "is", "are"), One(_environments, "its", "their"), One(_environments, "its", "their"))) iferr_return;
	}
	if (_volumes.IsPopulated())
	{
		notes.Append(FormatString("Cycles 4D: the @ @ @ not translated: what @ renders as a surface.", One(_volumes, "volume", "volumes"), Quoted(_volumes),
			One(_volumes, "is", "are"), One(_volumes, "its cache holds", "their caches hold"))) iferr_return;
	}
	if (!tags && _objectTags.IsPopulated())
	{
		notes.Append(FormatString("Cycles 4D: the object @ (cyObject) on @ @ not translated (\"Camera and Object Tags\" is off): @ visibility, shadow catcher, "
			"subdivision, motion blur, object id and smooth shading do nothing here.", One(_objectTags, "tag", "tags"), Quoted(_objectTags), One(_objectTags, "is", "are"),
			One(_objectTags, "its", "their"))) iferr_return;
	}
	else if (tags && _objectTagsExtra.IsPopulated())
	{
		notes.Append(FormatString("Cycles 4D: the object @ (cyObject) on @: @ subdivision, motion blur, object id and smooth shading are not translated (@ visibility and shadow catcher are).",
			One(_objectTagsExtra, "tag", "tags"), Quoted(_objectTagsExtra), One(_objectTagsExtra, "its", "their"), One(_objectTagsExtra, "its", "their"))) iferr_return;
	}
	if (_lightTags.IsPopulated() && (!lights || !scene))
	{
		notes.Append(FormatString("Cycles 4D: the light @ (cyLight) on @ @ not translated (only in a scene set up for Cycles 4D, with \"Lights and World\" on): @ "
			"as Cinema 4D's own @ (Cycles 4D renders @ otherwise).", One(_lightTags, "tag", "tags"), Quoted(_lightTags), One(_lightTags, "is", "are"),
			One(_lightTags, "the light renders", "the lights render"), One(_lightTags, "light", "lights"), One(_lightTags, "it", "them"))) iferr_return;
	}
	if (_lightTagsUnused.IsPopulated())
	{
		notes.Append(FormatString("Cycles 4D: the light @ (cyLight) on @ @ nothing here: only one on Cinema 4D's own lights is translated.",
			One(_lightTagsUnused, "tag", "tags"), Quoted(_lightTagsUnused), One(_lightTagsUnused, "does", "do"))) iferr_return;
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
	maxon::BaseArray<maxon::String> materials;
	materials.CopyFrom(_materials) iferr_return;
	for (maxon::Int i = 0; !lights && i < _screenMaterials.GetCount(); ++i)
	{
		AddName(materials, _screenMaterials[i]) iferr_return;
	}
	if (materials.IsPopulated())
	{
		notes.Append(FormatString("Cycles 4D: the @ @ @ not translated: a Cycles 4D material keeps its node graph in data of Cycles 4D's own that no public "
			"interface reads; the console's line for each material says what stands in.", One(materials, "material", "materials"), Quoted(materials),
			One(materials, "is", "are"))) iferr_return;
	}
	// The camera tag on the camera the render looks through (a tag on another camera changes nothing).
	const cinema::BaseTag* const cameraTag = camera ? camera->GetTag(CYCLES4D_CAMERA_TAG) : nullptr;
	if (cameraTag && !tags)
	{
		notes.Append(FormatString("Cycles 4D: the camera tag (cyCamera) on \"@\", the render camera, is not translated (\"Camera and Object Tags\" is off): its "
			"exposure, depth of field, motion blur and effects do nothing here.", camera->GetName())) iferr_return;
	}
	else if (cameraTag)
	{
		const maxon::BaseArray<maxon::String> left = UntranslatedCameraSettings(cameraTag) iferr_return;
		if (left.IsPopulated())
		{
			maxon::String text;
			for (maxon::Int i = 0; i < left.GetCount(); ++i)
				text += (i == 0 ? ""_s : "; "_s) + left[i];
			notes.Append(FormatString("Cycles 4D: the camera tag (cyCamera) on \"@\", the render camera: its exposure and depth of field are translated; @.",
				camera->GetName(), text)) iferr_return;
		}
	}
	if (scene)
	{
		notes.Append("Cycles 4D: the render settings hold Cycles 4D's (samples, bounces, exposure, motion blur, transparent background); they are not "
			"translated: Cycles Render's own are used."_s) iferr_return;
	}
	// The one line that says Cycles 4D's rule for Cinema 4D's lights is applied (cycles4d_lights.h, TranslateCycles4DSceneLight).
	if (scene && lights && _c4dLights.IsPopulated())
	{
		notes.Append(FormatString("Cycles 4D: the scene is set up for Cycles 4D (its render settings are in the render data), so Cinema 4D's @ @ @ as Cycles 4D "
			"renders them: @ brightness x 100 W (a cyLight tag's multiplier in place of the 100), falling off physically whatever @ Falloff says.",
			One(_c4dLights, "light", "lights"), Quoted(_c4dLights), One(_c4dLights, "renders", "render"), One(_c4dLights, "its", "their"),
			One(_c4dLights, "its", "their"))) iferr_return;
	}
	return maxon::OK;
}

} // namespace cyclesrender
