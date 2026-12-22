// SPDX-License-Identifier: Apache-2.0
// What else an OctaneRender scene has, named (octane_notes.h). Reading order: the helpers, an object's tags and Octane's objects,
// then the document's camera tag and render settings. Nothing named here is translated (what is translated is left out: the
// Imager's exposure, gamma, saturation, clip to white, vignetting, white point and highlight compression, the post processing's
// bloom, glare and chromatic aberration, the thin lens, the Object tag's camera, shadow and general visibility, instance ID and
// light pass mask); every default compared against is a new tag's or object's, read in c4dpy.

#include "c4d.h"

#include "octane_camera.h"
#include "octane_environment.h"
#include "octane_ids.h"
#include "octane_notes.h"
#include "octane_object.h"
#include "parameters.h"

namespace cyclesrender
{

// Two numbers of a description closer than this are the same setting.
static const maxon::Float64 SAME = 1e-6;

// "a", "a and b", "a, b and c".
static maxon::String Listed(const maxon::BaseArray<maxon::String>& items)
{
	maxon::String text;
	for (maxon::Int i = 0; i < items.GetCount(); ++i)
	{
		if (i > 0)
			text += (i == items.GetCount() - 1) ? " and "_s : ", "_s;
		text += items[i];
	}
	return text;
}

// An integer of Octane's render settings: through GetParameter, else from the container (the render layer's switch answers nothing
// through GetParameter while its group is hidden: dumped).
static maxon::Int32 SettingInt(const cinema::BaseList2D* node, maxon::Int32 id, maxon::Int32 fallback)
{
	const cinema::GeData data = GetParameterData(node, id);
	if (data.GetType() == cinema::DA_LONG)
		return data.GetInt32();
	const cinema::BaseContainer* const bc = node ? node->GetDataInstance() : nullptr;
	return bc ? bc->GetInt32(id, fallback) : fallback;
}

// Whether a setting is away from the value that changes nothing.
static maxon::Bool Differs(maxon::Float64 value, maxon::Float64 neutral)
{
	return maxon::Abs(value - neutral) > SAME;
}

static maxon::Bool Differs(const cinema::Vector& value, const cinema::Vector& neutral)
{
	return Differs(value.x, neutral.x) || Differs(value.y, neutral.y) || Differs(value.z, neutral.z);
}

// The first tag of @p type on @p op, or nullptr.
static const cinema::BaseTag* FindTag(const cinema::BaseObject* op, maxon::Int32 type)
{
	for (const cinema::BaseTag* tag = op ? op->GetFirstTag() : nullptr; tag; tag = tag->GetNext())
	{
		if (tag->GetType() == type)
			return tag;
	}
	return nullptr;
}

// Whether @p op is Octane's Vectron or one of its operators (OCTANE_VECTRON_FAMILY, scene/octane_ids.h).
static maxon::Bool IsVectronFamily(const cinema::BaseObject* op)
{
	if (!op)
		return false;
	for (const maxon::Int32 type : OCTANE_VECTRON_FAMILY)
	{
		if (op->GetType() == type)
			return true;
	}
	return false;
}

// --- An object ------------------------------------------------------------------------------------------------------------------

// The Octane Object tag's settings that differ from a new tag's, by what they are.
static maxon::Result<void> ObjectTagItems(const cinema::BaseTag* tag, maxon::BaseArray<maxon::String>& items)
{
	iferr_scope;
	maxon::BaseArray<maxon::String> hidden;
	if (!GetBoolParameter(tag, OBJTAG_DIRT_VISIBILITY, true))
	{
		hidden.Append("dirt visibility"_s) iferr_return;
	}
	if (!GetBoolParameter(tag, OBJTAG_CURVATURE_VISIBILITY, true))
	{
		hidden.Append("curvature visibility"_s) iferr_return;
	}
	if (!GetBoolParameter(tag, OBJTAG_ROUNDEDGE_VISIBILITY, true))
	{
		hidden.Append("round edges visibility"_s) iferr_return;
	}
	if (hidden.IsPopulated())
	{
		items.Append(Listed(hidden) + " off"_s) iferr_return;
	}
	if (GetIntParameter(tag, OBJTAG_LAYER_ID, 1) != 1)
	{
		items.Append(FormatString("render layer ID @", GetIntParameter(tag, OBJTAG_LAYER_ID, 1))) iferr_return;
	}
	if (GetIntParameter(tag, OBJTAG_BAKE_ID, 1) != 1)
	{
		items.Append(FormatString("baking group ID @", GetIntParameter(tag, OBJTAG_BAKE_ID, 1))) iferr_return;
	}
	if (GetIntParameter(tag, OBJTAG_MOTION_BLUR, OBJTAG_MOTION_BLUR_TRANSFORM) != OBJTAG_MOTION_BLUR_TRANSFORM)
	{
		items.Append("object motion blur (its motion data)"_s) iferr_return;
	}
	if (GetIntParameter(tag, OBJTAG_SUBDIVISION, 0) > 0)
	{
		items.Append(FormatString("subdivision level @", GetIntParameter(tag, OBJTAG_SUBDIVISION, 0))) iferr_return;
	}
	if (GetBoolParameter(tag, OBJTAG_RENDER_AS_HAIR, false))
	{
		items.Append("\"Render As Hair\""_s) iferr_return;
	}
	if (GetIntParameter(tag, OBJTAG_PARTICLES, 0) != 0)
	{
		items.Append("particle rendering"_s) iferr_return;
	}
	if (GetBoolParameter(tag, OBJTAG_MESHLET, false))
	{
		items.Append("meshlet"_s) iferr_return;
	}
	// The light pass mask is translated as light linking (0.5.0), but for the environment, whose light Blender cannot keep from an object.
	if (OctaneMaskKeepsEnvironment(tag))
	{
		items.Append("light pass mask's \"env\" switch (the environment still lights it)"_s) iferr_return;
	}
	return maxon::OK;
}

// What Octane makes of each of its objects that Octane alone builds, for the console; nullptr for any other object.
static const maxon::Char* OctaneOnlyObject(const cinema::BaseObject* op)
{
	if (IsVectronFamily(op))
		return "Octane's Vectron (a signed distance field Octane builds when it renders) is not translated";
	switch (op->GetType())
	{
		case OCTANE_ORBX_LOADER: return "Octane's ORBX Loader (a scene in Octane's own file format) is not translated";
		case OCTANE_DECAL: return "Octane's Decal (a picture Octane lays onto the surfaces in its box) is not translated";
		case OCTANE_UNIT_VOLUME: return "Octane's Unit Volume (a box of a medium) is not translated";
		default: return nullptr;
	}
}

maxon::Result<void> NoteOctaneObject(const cinema::BaseObject* op, maxon::BaseArray<maxon::String>& notes)
{
	iferr_scope;
	if (!op)
		return maxon::OK;
	if (const cinema::BaseTag* const tag = FindTag(op, OCTANE_OBJECT_TAG))
	{
		maxon::BaseArray<maxon::String> items;
		ObjectTagItems(tag, items) iferr_return;
		if (items.IsPopulated())
		{
			notes.Append(FormatString("Object \"@\": its Octane Object tag's @ @ not translated.", op->GetName(), Listed(items), items.GetCount() == 1 ? "is"_s : "are"_s)) iferr_return;
		}
	}
	if (const cinema::BaseTag* const rest = FindTag(op, OCTANE_REST_POSITION_TAG))
	{
		if (GetBoolParameter(rest, RESTPOSITION_ENABLED, true))
		{
			notes.Append(FormatString("Object \"@\": its Octane Rest Position tag is not translated.", op->GetName())) iferr_return;
		}
	}
	// Octane's own objects: named where they are switched on, once per Vectron (its operators sit below it).
	const maxon::Char* const what = OctaneOnlyObject(op);
	if (what && op->GetDeformMode() && !(IsVectronFamily(op) && IsVectronFamily(op->GetUp())))
	{
		// None has a cache at its defaults (measured), so it renders nothing here; one that has (none seen) renders as that.
		const maxon::String rest = op->GetCache() ? "; what Cinema 4D builds of it renders in its place."_s : "; it renders nothing."_s;
		notes.Append(FormatString("Object \"@\": @", op->GetName(), maxon::String(what) + rest)) iferr_return;
	}
	return maxon::OK;
}

// --- The document -----------------------------------------------------------------------------------------------------------------

// The Camera tag's Imager values that differ from a new tag's, while its Imager is on (off, none of them counts: measured). Exposure,
// gamma, saturation, clip to white, vignetting, white point and highlight compression are translated (0.4.0)
// (scene/octane_camera.h): never named, as Redshift's effects are not while their switch leaves them out.
static maxon::Result<void> ImagerItems(const cinema::BaseTag* tag, maxon::BaseArray<maxon::String>& items)
{
	iferr_scope;
	if (GetIntParameter(tag, OCTCAM_RESPONSE, OCTCAM_RESPONSE_SRGB) != OCTCAM_RESPONSE_SRGB || GetBoolParameter(tag, OCTCAM_NEUTRAL_RESPONSE, false))
	{
		items.Append("response curve"_s) iferr_return;
	}
	if (GetStringParameter(tag, OCTCAM_CUSTOM_LUT).IsPopulated() || GetFilenameParameter(tag, OCTCAM_CUSTOM_LUT).IsPopulated() ||
		GetIntParameter(tag, OCTCAM_LUT_PRESET, 0) != 0)
	{
		items.Append("LUT"_s) iferr_return;
	}
	if (GetBoolParameter(tag, OCTCAM_ACES_TONEMAP, false))
	{
		items.Append("ACES tone mapping"_s) iferr_return;
	}
	if (GetBoolParameter(tag, OCTCAM_OCIO_OVERRIDE, false))
	{
		items.Append("OCIO view"_s) iferr_return;
	}
	if (GetBoolParameter(tag, OCTCAM_DENOISER, false))
	{
		items.Append("denoiser"_s) iferr_return;
	}
	if (GetIntParameter(tag, OCTCAM_UPSAMPLER, 0) != 0)
	{
		items.Append("upsampler"_s) iferr_return;
	}
	return maxon::OK;
}

// The Camera tag's settings on @p camera that change the picture, differ from a new tag's and are not translated.
static maxon::Result<void> CameraTagItems(const cinema::BaseObject* camera, const cinema::BaseTag* tag, maxon::BaseArray<maxon::String>& items)
{
	iferr_scope;
	static const maxon::Char* const TYPES[] = { "Thinlens", "Panoramic", "Baking", "OSL", "OSL baking", "Universal", "Realistic lens" };
	static const maxon::Char* const UNIVERSAL_MODES[] = { "", "Thinlens", "Orthographic", "Fisheye", "Equirectangular", "Cubemap" };
	const maxon::Int32 type = GetIntParameter(tag, OCTCAM_TYPE, 0);
	const maxon::Int32 mode = GetIntParameter(tag, OCTCAM_UNIVERSAL_MODE, OCTCAM_UNIVERSAL_THINLENS);
	// The Universal camera in its mode Thinlens renders as the camera's own perspective with the thin lens's depth of field (0.5.0).
	const maxon::Bool universal = type == OCTCAM_TYPE_UNIVERSAL;
	if (universal && mode != OCTCAM_UNIVERSAL_THINLENS)
	{
		const maxon::String name = mode > 0 && mode < maxon::Int32(sizeof(UNIVERSAL_MODES) / sizeof(UNIVERSAL_MODES[0])) ? maxon::String(UNIVERSAL_MODES[mode]) :
			FormatString("@", mode);
		items.Append(FormatString("camera type \"Universal\" in the mode \"@\"", name)) iferr_return;
	}
	else if (type != 0 && !universal)
	{
		const maxon::String name = type > 0 && type < maxon::Int32(sizeof(TYPES) / sizeof(TYPES[0])) ? maxon::String(TYPES[type]) : FormatString("@", type);
		items.Append(FormatString("camera type \"@\"", name)) iferr_return;
	}
	// What of the Universal camera's lens Blender's thin lens has no counterpart for (0.5.0), where its depth of field is translated.
	if (universal && IsOctaneThinLensTranslated(camera))
	{
		const maxon::Int32 shape = GetIntParameter(tag, OCTCAM_APERTURE_SHAPE, OCTCAM_SHAPE_CIRCULAR);
		if (shape == OCTCAM_SHAPE_NOTCHED || shape == OCTCAM_SHAPE_CUSTOM)
		{
			items.Append(shape == OCTCAM_SHAPE_NOTCHED ? "notched aperture (rendered round)"_s : "custom aperture (rendered round)"_s) iferr_return;
		}
		if (Differs(GetFloatParameter(tag, OCTCAM_OBSTRUCTION, 0.0), 0.0))
		{
			items.Append("central obstruction"_s) iferr_return;
		}
		if (Differs(GetFloatParameter(tag, OCTCAM_OPTICAL_VIGNETTING, 0.0), 0.0))
		{
			items.Append("optical vignetting"_s) iferr_return;
		}
		if (GetBoolParameter(tag, OCTCAM_SPLIT_FOCUS, false))
		{
			items.Append("split-focus diopter"_s) iferr_return;
		}
		maxon::Bool aberrations = false;
		for (maxon::Int32 id = OCTCAM_ABERRATION_FIRST; id <= OCTCAM_ABERRATION_LAST; ++id)
			aberrations = aberrations || Differs(GetFloatParameter(tag, id, 0.0), 0.0);
		if (aberrations)
		{
			items.Append("aberrations"_s) iferr_return;
		}
		if (GetBoolParameter(tag, OCTCAM_DISTORTION_TEXTURE, false) || Differs(GetFloatParameter(tag, OCTCAM_SPHERICAL_DISTORTION, 0.0), 0.0) ||
			Differs(GetFloatParameter(tag, OCTCAM_BARREL, 0.0), 0.0) || Differs(GetFloatParameter(tag, OCTCAM_BARREL_CORNERS, 0.0), 0.0))
		{
			items.Append("Universal camera's distortion"_s) iferr_return;
		}
	}
	if (GetBoolParameter(tag, OCTCAM_ORTHOGRAPHIC, false))
	{
		items.Append("orthographic"_s) iferr_return;
	}
	if (Differs(GetFloatParameter(tag, OCTCAM_DISTORTION, 0.0), 0.0))
	{
		items.Append("distortion"_s) iferr_return;
	}
	if (Differs(GetVectorParameter(tag, OCTCAM_LENS_SHIFT, cinema::Vector(0.0)), cinema::Vector(0.0)))
	{
		items.Append("lens shift"_s) iferr_return;
	}
	// The thin lens's depth of field is translated on a perspective camera (0.4.0); another camera type's, an orthographic one's
	// or one of a Cinema 4D camera of another projection is not.
	if (GetFloatParameter(tag, OCTCAM_APERTURE, 0.0) > SAME && !IsOctaneThinLensTranslated(camera))
	{
		items.Append("depth of field"_s) iferr_return;
	}
	if (GetIntParameter(tag, OCTCAM_STEREO_OUTPUT, 0) != 0)
	{
		items.Append("stereo output"_s) iferr_return;
	}
	if (GetBoolParameter(tag, OCTCAM_IMAGER, false))
	{
		maxon::BaseArray<maxon::String> imager;
		ImagerItems(tag, imager) iferr_return;
		if (imager.IsPopulated())
		{
			items.Append(FormatString("Imager (@)", Listed(imager))) iferr_return;
		}
	}
	// Post processing: bloom, glare and chromatic aberration are translated (0.4.0: ReadOctanePost, which names what of them is
	// not); the lens flare and the volume effects have no counterpart.
	if (GetBoolParameter(tag, OCTCAM_POST, false))
	{
		maxon::BaseArray<maxon::String> post;
		if (GetFloatParameter(tag, OCTCAM_LENS_FLARE, 0.0) > SAME)
		{
			post.Append("lens flare"_s) iferr_return;
		}
		if (GetBoolParameter(tag, OCTCAM_LIGHT_BEAMS, false))
		{
			post.Append("light beams"_s) iferr_return;
		}
		if (GetBoolParameter(tag, OCTCAM_POST_FOG, false))
		{
			post.Append("fog"_s) iferr_return;
		}
		if (post.IsPopulated())
		{
			items.Append(FormatString("post processing (@)", Listed(post))) iferr_return;
		}
	}
	if (GetBoolParameter(tag, OCTCAM_MOTION_BLUR, false))
	{
		items.Append("motion blur"_s) iferr_return;
	}
	return maxon::OK;
}

maxon::Result<void> NoteOctaneScene(const cinema::BaseDocument* doc, const cinema::BaseObject* camera, maxon::BaseArray<maxon::String>& notes)
{
	iferr_scope;
	if (const cinema::BaseTag* const tag = FindTag(camera, OCTANE_CAMERA_TAG))
	{
		maxon::BaseArray<maxon::String> items;
		CameraTagItems(camera, tag, items) iferr_return;
		if (items.IsPopulated())
		{
			notes.Append(FormatString("Camera \"@\": its Octane Camera tag's @ @ not translated.", camera->GetName(), Listed(items), items.GetCount() == 1 ? "is"_s : "are"_s)) iferr_return;
		}
	}

	// Octane's render settings, in a document that renders with them or keeps them beside Cycles Render.
	const cinema::BaseVideoPost* const post = FindOctaneRenderer(doc);
	if (!post)
		return maxon::OK;
	const maxon::Int32 kernel = SettingInt(post, OCTANE_KERNEL, 2);
	if (SettingInt(post, OCTANE_KERNEL_OVERRIDE, 0) != 0 && (kernel == OCTANE_KERNEL_INFO || kernel == OCTANE_KERNEL_PMC || kernel == OCTANE_KERNEL_PHOTON))
	{
		const maxon::String name = kernel == OCTANE_KERNEL_INFO ? "Info channel"_s : (kernel == OCTANE_KERNEL_PMC ? "PMC"_s : "Photon tracing"_s);
		notes.Append(FormatString("Render settings: Octane's kernel \"@\" is not translated; the scene renders with the engine of Cycles Render's own settings.", name)) iferr_return;
	}
	if (SettingInt(post, OCTANE_CLAY, 0) != 0)
	{
		notes.Append("Render settings: Octane's clay rendering is not translated; materials render as they are."_s) iferr_return;
	}
	if (SettingInt(post, OCTANE_RENDER_LAYERS, 0) != 0)
	{
		notes.Append("Render settings: Octane's render layers are not translated; every object renders."_s) iferr_return;
	}
	if (SettingInt(post, OCTANE_PASSES, 0) != 0)
	{
		notes.Append("Render settings: Octane's render passes are not translated; Cycles Render's own passes are set on its AOVs tab."_s) iferr_return;
	}
	if (SettingInt(post, OCTANE_AOV_GROUPS, 0) > 0 || SettingInt(post, OCTANE_RENDER_AOVS, 0) > 0)
	{
		notes.Append("Render settings: Octane's AOVs are not translated; Cycles Render's own passes are set on its AOVs tab."_s) iferr_return;
	}
	return maxon::OK;
}

} // namespace cyclesrender
