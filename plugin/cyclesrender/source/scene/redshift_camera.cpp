// SPDX-License-Identifier: Apache-2.0
// A Redshift camera's exposure, depth of field and effects on the picture (redshift_camera.h), in that order. The
// measurements behind every number here are in docs/reference/c4d-sdk.md, "The Redshift camera's exposure", "The Redshift
// camera's depth of field" and "The Redshift camera's effects".

#include "c4d.h"
#include "drendersettings.h"
#include "drsfile.h"
#include "drsposteffects.h"
#include "maxon/atomictypes.h"
#include "orscamera.h"

#include "../sdk_compat.h"
#include "camera_export.h"
#include "light_export.h"
#include "parameters.h"
#include "imager_export.h"
#include "redshift_camera.h"
#include "tcyclescamera.h"
#include "redshift_ids.h"

namespace cyclesrender
{

// The parameters read, as the four SDKs' orscamera.h number them (enum members counted from 7000, 8100 and
// 8300 there): the numbers were measured with these values, so a header that moved one would be noticed here.
static_assert(RSCAMERAOBJECT_EXPOSURE_TYPE == 7016 && RSCAMERAOBJECT_SHUTTER_TYPE == 7017 && RSCAMERAOBJECT_WHITE_POINT == 7019,
	"the Redshift camera's exposure ids moved");
static_assert(RSCAMERAOBJECT_SHUTTER_TIME_RATIO == 8101 && RSCAMERAOBJECT_TONE_MAPPING_ENABLED == 8301, "the Redshift camera's shutter ids moved");

// "Filmic" at EV 0, ISO 100, a 60th of a second and f/8 (the values of a new camera): measured 2.8711 to 2.8716 at
// dome values 0.02 to 1, the same in Redshift 3.6.04, 2026.3 and 2027.0 under the Units Mode "Disabled" or "Custom".
static const maxon::Float64 FILMIC_FACTOR = 2.8715;
// Under the Units Mode "Project Settings" (Redshift 2026 on), "Filmic" is 683/10000 as bright (0.1961 measured),
// whatever the document's unit, the Export Units or "Image Units Scale": the pair of constants Redshift's
// photometric units also have between the two modes (light_export.cpp, RedshiftUnitsModeFactor).
static const maxon::Float64 PROJECT_SETTINGS_FACTOR = 683.0 / 10000.0;
// The least the factor is written as (a factor of 0 has no stops): Blender's picture is black there.
static const maxon::Float64 DARKEST_STOPS = -100.0;

// Whether this Redshift has the Units Mode in its render settings (2026 and 2027 do; Redshift 3.6.04, Cinema 4D
// 2024's, has "Legacy Units" instead, and its "Filmic" counts with FILMIC_FACTOR whatever they say, measured). Asked
// once from the description of Redshift's renderer: Redshift does not change in a session.
static maxon::Bool HasUnitsMode(const cinema::BaseVideoPost* post)
{
	static maxon::AtomicInt32 known;   // 0 not yet asked, 1 yes, 2 no
	const maxon::Int32 state = known.Load();
	if (state != 0)
		return state == 1;
	maxon::Bool found = false;
	cinema::BaseVideoPost* made = post ? nullptr : cinema::BaseVideoPost::Alloc(REDSHIFT_RENDERER);
	const cinema::BaseVideoPost* const asked = post ? post : made;
	cinema::AutoAlloc<cinema::Description> description;
	if (asked && description && asked->GetDescription(description, cinema::DESCFLAGS_DESC::NONE))
		found = description->GetParameterI(ConstDescIDLevel(REDSHIFT_RENDERER_UNIT_MODE), nullptr) != nullptr;
	if (made)
		cinema::BaseVideoPost::Free(made);
	// Without Redshift there is nothing to ask, and nothing to remember.
	if (asked)
		known.Set(found ? 1 : 2);
	return found;
}

// "Filmic"'s constant for this document: Redshift's Units Mode decides, where it has one. Without Redshift's render
// settings in the document it is what new ones have ("Project Settings").
static maxon::Float64 FilmicFactor(const cinema::BaseDocument* doc)
{
	const cinema::BaseVideoPost* const post = FindRedshiftRenderer(doc);
	if (!HasUnitsMode(post))
		return FILMIC_FACTOR;
	const maxon::Int32 mode = post ? GetIntParameter(post, REDSHIFT_RENDERER_UNIT_MODE, REDSHIFT_RENDERER_UNIT_MODE_PROJECT)
		: REDSHIFT_RENDERER_UNIT_MODE_PROJECT;
	return mode == REDSHIFT_RENDERER_UNIT_MODE_PROJECT ? FILMIC_FACTOR * PROJECT_SETTINGS_FACTOR : FILMIC_FACTOR;
}

// The exposure time "Filmic" counts with, in seconds; 0 when the camera's values give none.
static maxon::Float64 ExposureTime(const cinema::BaseObject* camera)
{
	if (GetIntParameter(camera, RSCAMERAOBJECT_SHUTTER_TYPE, RSCAMERAOBJECT_SHUTTER_TYPE_STILL) == RSCAMERAOBJECT_SHUTTER_TYPE_MOVIE)
	{
		// "Movie": the shutter is open for its angle's share of a frame, at the frame rate of the render settings (not the
		// document's: in Cinema 4D 2024, where the two can differ, Redshift followed the render settings' one; measured).
		const cinema::BaseDocument* const doc = camera->GetDocument();
		const cinema::RenderData* const renderData = doc ? doc->GetActiveRenderData() : nullptr;
		maxon::Float64 rate = renderData ? GetFloatParameter(renderData, RDATA_FRAMERATE, 0.0) : 0.0;
		if (rate <= 0.0 && doc)
			rate = maxon::Float64(doc->GetFps());
		const maxon::Float64 angle = GetFloatParameter(camera, RSCAMERAOBJECT_SHUTTER_ANGLE, maxon::PI);
		return rate > 0.0 && angle > 0.0 ? angle / (maxon::PI2 * rate) : 0.0;
	}
	// "Still": the Shutter Time is the denominator of the time, 60 for a 60th of a second.
	const maxon::Float64 denominator = GetFloatParameter(camera, RSCAMERAOBJECT_SHUTTER_TIME_RATIO, 60.0);
	return denominator > 0.0 ? 1.0 / denominator : 0.0;
}

maxon::Result<RedshiftExposure> ReadRedshiftExposure(const cinema::BaseObject* camera)
{
	iferr_scope;
	RedshiftExposure exposure;
	if (!camera || camera->GetType() != Orscamera)
		return exposure;
	const maxon::String name = camera->GetName();
	maxon::Float64 factor = maxon::Pow(2.0, GetFloatParameter(camera, RSCAMERAOBJECT_EXPOSURE, 0.0));
	const maxon::Int32 type = GetIntParameter(camera, RSCAMERAOBJECT_EXPOSURE_TYPE, RSCAMERAOBJECT_EXPOSURE_TYPE_EV_ONLY);
	if (type == RSCAMERAOBJECT_EXPOSURE_TYPE_FILMIC)
	{
		const maxon::Float64 iso = GetFloatParameter(camera, RSCAMERAOBJECT_ISO, 100.0);
		const maxon::Float64 fNumber = GetFloatParameter(camera, RSCAMERAOBJECT_FNUMBER_VALUE, 8.0);
		const maxon::Float64 seconds = ExposureTime(camera);
		if (iso > 0.0 && fNumber > 0.0 && seconds > 0.0)
		{
			factor *= FilmicFactor(camera->GetDocument()) * (iso / 100.0) * (60.0 * seconds) * maxon::Sqr(8.0 / fNumber);
		}
		else
		{
			exposure.notes.Append(FormatString("Camera \"@\": its \"Filmic\" exposure has no exposure time, sensitivity or aperture; only its EV is translated.", name)) iferr_return;
		}
	}
	else if (type != RSCAMERAOBJECT_EXPOSURE_TYPE_EV_ONLY)
	{
		// The SDKs from 2026 on list an automatic type, which Redshift 2027.0 does not offer [untested].
		exposure.notes.Append(FormatString("Camera \"@\": its exposure type @ is not translated; only its EV is.", name, type)) iferr_return;
	}
	exposure.stops = factor > 0.0 ? maxon::Max(maxon::Log2(factor), DARKEST_STOPS) : DARKEST_STOPS;
	return exposure;
}

//----------------------------------------------------------------------------------------
// Depth of field (ReadRedshiftDepthOfField). Measured with Redshift 2027.0.0 against Cycles of Blender 5.2.3 (small
// emitting balls before and behind the focus, the blur's radius from the second moment of its light;
// docs/reference/c4d-sdk.md, "The Redshift camera's depth of field", has every number).
//----------------------------------------------------------------------------------------

static_assert(RSCAMERAOBJECT_FOCUS_DISTANCE == 1010 && RSCAMERAOBJECT_TARGETOBJECT == 1130 && RSCAMERAOBJECT_FNUMBER_VALUE == 1201 &&
	RSCAMERAOBJECT_APERTURE_SHAPE == 1300 && RSCAMERAOBJECT_APERTURE_ASPECT == 1306 && RSCAMERAOBJECT_FOCUS_OFFSET == 7901 &&
	RSCAMERAOBJECT_BOKEH_ENABLED == 8002, "the Redshift camera's depth of field ids moved");

// Blender's most blades (rna_camera.cc: aperture_blades 0 to 16); Redshift's go to 64.
static const maxon::Int32 BLENDER_MOST_BLADES = 16;

// The angle (radians) a polygon of @p blades sides is turned by in Blender for Redshift's @p angle: Redshift's polygon
// lies half a side turned against Blender's at the same angle (measured: five blades 36 degrees, six 30), and both turn
// the same way. Kept within Blender's range, -pi to pi.
static maxon::Float64 BladeRotation(maxon::Int32 blades, maxon::Float64 angle)
{
	maxon::Float64 rotation = angle + maxon::PI / maxon::Float64(blades);
	rotation = maxon::FMod(rotation, maxon::PI2 / maxon::Float64(blades));
	if (rotation > maxon::PI / maxon::Float64(blades))
		rotation -= maxon::PI2 / maxon::Float64(blades);
	if (rotation < -maxon::PI / maxon::Float64(blades))
		rotation += maxon::PI2 / maxon::Float64(blades);
	return rotation;
}

// A Redshift camera's Bokeh.
static void ReadRedshiftCameraBokeh(const cinema::BaseObject* camera, CameraValues& values)
{
	if (!GetBoolParameter(camera, RSCAMERAOBJECT_BOKEH_ENABLED, false))
		return;
	maxon::Float64 fStop = GetFloatParameter(camera, RSCAMERAOBJECT_FNUMBER_VALUE, 8.0);
	// "Spherical Aberration" s spreads the aperture's samples as r = u^(1 / 2s) (u uniform): 1 is the even disc, below 1
	// the light gathers in the middle and 0 renders sharp (measured: s 0.5 gives 0.816 of the disc's mean square radius,
	// sqrt(2s / (s + 1)), and 0 no blur at all). Blender's aperture is even: the f-number is raised so that the mean
	// square radius is Redshift's.
	const maxon::Float64 aberration = GetFloatParameter(camera, RSCAMERAOBJECT_APERTURE_SPHERICAL_ABBERATION, 1.0);
	if (aberration <= 0.0 || fStop <= 0.0)
		return;    // sharp in Redshift: left as with Bokeh off, where the Render Settings' own "Depth of Field" decides
	if (maxon::Abs(aberration - 1.0) > 1e-4)
	{
		fStop /= maxon::Sqrt(2.0 * aberration / (aberration + 1.0));
		values.notes |= CAMERANOTE::BOKEH_ABERRATION;
	}
	// "Aspect" a stretches the aperture across by a and squeezes it upright by 1 / a (its surface kept; measured: a 2 gives
	// a bokeh 3.8 times as wide as high where a round one is 1.0, the same in Cycles with this); Blender's ratio r divides
	// its width by r: r = 1 / a^2 with the aperture made 1 / a as large.
	const maxon::Float64 aspect = GetFloatParameter(camera, RSCAMERAOBJECT_APERTURE_ASPECT, 1.0);
	maxon::Float64 ratio = 1.0;
	if (aspect > 0.0 && maxon::Abs(aspect - 1.0) > 1e-6)
	{
		ratio = 1.0 / (aspect * aspect);
		fStop *= aspect;
	}

	values.dof = CAMERADOF::ON;
	values.fStop = fStop;
	values.ratio = ratio;
	values.blades = 0;
	values.bladeRotation = 0.0;
	const maxon::Int32 shape = GetIntParameter(camera, RSCAMERAOBJECT_APERTURE_SHAPE, RSCAMERAOBJECT_APERTURE_SHAPE_CIRCULAR);
	if (shape == RSCAMERAOBJECT_APERTURE_SHAPE_BLADED)
	{
		// The polygon inside the aperture's circle in both (measured: five blades 0.877 of the round bokeh's radius in
		// Redshift, 0.874 in Cycles).
		const maxon::Int32 blades = GetIntParameter(camera, RSCAMERAOBJECT_APERTURE_BLADES, 5);
		if (blades > BLENDER_MOST_BLADES)
		{
			values.notes |= CAMERANOTE::BOKEH_BLADES;
		}
		else if (blades >= 3)
		{
			values.blades = blades;
			values.bladeRotation = BladeRotation(blades, GetFloatParameter(camera, RSCAMERAOBJECT_APERTURE_ANGLE, 0.0));
		}
	}
	else if (shape == RSCAMERAOBJECT_APERTURE_SHAPE_IMAGE)
	{
		values.notes |= CAMERANOTE::BOKEH_IMAGE;
	}

	// The focus: a focus object's straight distance from the camera plus the Offset (measured: an object 200 ahead and
	// 150 aside focuses at 250, not at its 200 along the view axis; the Offset counts only with a focus object), else
	// the Focus Distance. "Auto Focus Distance" (Redshift 2026 on) measures the surface ahead when Redshift renders,
	// which the camera's Focus Distance holds only now and then (docs/reference/c4d-sdk.md, "Cameras and views").
	values.focusDistance = GetFloatParameter(camera, RSCAMERAOBJECT_FOCUS_DISTANCE, 2000.0);
	const cinema::GeData link = GetParameterData(camera, RSCAMERAOBJECT_TARGETOBJECT);
	const cinema::BaseList2D* const linked = link.GetType() == cinema::DA_ALIASLINK ? link.GetLink(camera->GetDocument(), Obase) : nullptr;
	const cinema::BaseObject* const focus = static_cast<const cinema::BaseObject*>(linked);
	if (focus)
		values.focusDistance = (focus->GetMg().off - camera->GetMg().off).GetLength() + GetFloatParameter(camera, RSCAMERAOBJECT_FOCUS_OFFSET, 0.0);
	else if (GetBoolParameter(camera, REDSHIFT_CAMERA_AUTO_FOCUS, false))
		values.notes |= CAMERANOTE::BOKEH_AUTO_FOCUS;
}

// (Defined with the effects below.)
static const cinema::BaseVideoPost* FindPostEffects(const cinema::BaseDocument* doc);

// The bokeh group of the RS Camera tag (Trscamera) and of the RS Post-Effects video post (VPrsposteffects) has the same
// numbers in both (drsposteffects.h, REDSHIFT_POSTEFFECTS_DOF_...); in the tag next to its "Override".
static_assert(REDSHIFT_POSTEFFECTS_DOF_ENABLED == 11000 && REDSHIFT_POSTEFFECTS_DOF_BOKE_IMAGE_ENABLED == 11008 && REDSHIFT_POSTEFFECTS_DOF_OVERRIDE == 11011,
	"the RS Post-Effects' bokeh ids moved");

// Whether Redshift honours the RS Camera tag and the RS Post-Effects' bokeh in @p doc rather than a Redshift camera's own Bokeh:
// its scene hook's switch REDSHIFT_HOOK_NATIVE_CAMERAS is off (measured, Redshift 2027.0: on in every new document, where a
// tag's and the video post's bokeh do nothing and a Redshift camera's Bokeh acts; off in a scene saved by Redshift 2025, where
// it is the other way round). Without the hook (an older Redshift) the tag and the video post count [untested].
static maxon::Bool LegacyBokeh(const cinema::BaseDocument* doc)
{
	const cinema::BaseSceneHook* const hook = doc ? doc->FindSceneHook(REDSHIFT_SCENE_HOOK) : nullptr;
	return !hook || !GetBoolParameter(hook, REDSHIFT_HOOK_NATIVE_CAMERAS, true);
}

// The camera's focus as Redshift derives it from a camera: a focus object's straight distance (as a Redshift camera's,
// measured with a Cinema 4D camera too), else its Focus Distance (1010 on both kinds).
static maxon::Float64 CameraFocus(const cinema::BaseObject* camera)
{
	const cinema::GeData link = GetParameterData(camera, RSCAMERAOBJECT_TARGETOBJECT);
	const cinema::BaseList2D* const linked = link.GetType() == cinema::DA_ALIASLINK ? link.GetLink(camera->GetDocument(), Obase) : nullptr;
	if (linked)
		return (static_cast<const cinema::BaseObject*>(linked)->GetMg().off - camera->GetMg().off).GetLength();
	return GetFloatParameter(camera, RSCAMERAOBJECT_FOCUS_DISTANCE, 2000.0);
}

// The group's "CoC Radius" in metres: the lens's aperture radius in Redshift's own unit (measured in a document in centimetres:
// 4 under the Units Mode "Disabled" gives the blur of a 4 cm aperture radius, under "Project Settings" that of 4 mm; "Custom",
// in its Export Units, and other document units untested).
static maxon::Float64 CocRadiusMetres(const cinema::BaseDocument* doc, maxon::Float64 radius)
{
	const Coords coords = Coords::FromDocument(doc);
	const cinema::BaseVideoPost* const post = FindRedshiftRenderer(doc);
	if (!post || !HasUnitsMode(post))
		return radius * coords.GetScale();
	const maxon::Int32 mode = GetIntParameter(post, REDSHIFT_RENDERER_UNIT_MODE, REDSHIFT_RENDERER_UNIT_MODE_PROJECT);
	if (mode == REDSHIFT_RENDERER_UNIT_MODE_DISABLED)
		return radius * coords.GetScale();
	if (mode == REDSHIFT_RENDERER_UNIT_MODE_CUSTOM)
		return radius * Coords::UnitScaleMetres(GetParameterData(post, REDSHIFT_RENDERER_EXPORT_SCALE), 0.01);
	return radius * 0.001;
}

// The bokeh group of the RS Camera tag or RS Post-Effects (@p group) for @p camera. Measured against Redshift 2027.0 with the
// hook switched off: "Derive from Camera" 2 takes the camera's focus (CameraFocus) and f-number and gives exactly a Redshift
// camera's blur; 1 the camera's focus and the group's CoC Radius; 0 both from the group. "Power" p acts as a Redshift camera's
// "Spherical Aberration" (p 2: 1.156 of the even disc's mean square radius, 0.5: 0.816), "Aspect" as its Aspect, the blades as
// its Bladed diaphragm (0 round), with the Blade Angle in turns (0.1: 36 degrees).
static void ReadPostEffectsBokeh(const cinema::BaseObject* camera, const cinema::BaseList2D* group, CameraValues& values)
{
	if (!GetBoolParameter(group, REDSHIFT_POSTEFFECTS_DOF_ENABLED, false))
		return;
	const cinema::BaseDocument* const doc = camera->GetDocument();
	const maxon::Int32 derive = GetIntParameter(group, REDSHIFT_POSTEFFECTS_DOF_DERIVE_CAMERA, REDSHIFT_POSTEFFECTS_DOF_DERIVE_CAMERA_FOCUS_DISTANCE_RADIUS);
	maxon::Float64 fStop = GetFloatParameter(camera, RSCAMERAOBJECT_FNUMBER_VALUE, 8.0);
	if (derive != REDSHIFT_POSTEFFECTS_DOF_DERIVE_CAMERA_FOCUS_DISTANCE_RADIUS)
	{
		const maxon::Float64 radius = CocRadiusMetres(doc, GetFloatParameter(group, REDSHIFT_POSTEFFECTS_DOF_RADIUS, 1.0));
		fStop = radius > 0.0 ? values.focalLength * 0.001 / (2.0 * radius) : 0.0;
	}
	const maxon::Float64 power = GetFloatParameter(group, REDSHIFT_POSTEFFECTS_DOF_POWER, 1.0);
	if (power <= 0.0 || fStop <= 0.0)
		return;    // sharp in Redshift (as in ReadRedshiftCameraBokeh)
	if (maxon::Abs(power - 1.0) > 1e-4)
	{
		fStop /= maxon::Sqrt(2.0 * power / (power + 1.0));
		values.notes |= CAMERANOTE::BOKEH_POWER;
	}
	const maxon::Float64 aspect = GetFloatParameter(group, REDSHIFT_POSTEFFECTS_DOF_ASPECT, 1.0);
	values.ratio = 1.0;
	if (aspect > 0.0 && maxon::Abs(aspect - 1.0) > 1e-6)
	{
		values.ratio = 1.0 / (aspect * aspect);
		fStop *= aspect;
	}
	values.dof = CAMERADOF::ON;
	values.fStop = fStop;
	values.focusDistance = derive == REDSHIFT_POSTEFFECTS_DOF_DERIVE_CAMERA_NONE ? GetFloatParameter(group, REDSHIFT_POSTEFFECTS_DOF_FOCUS_DISTANCE, 100.0) : CameraFocus(camera);
	values.blades = 0;
	values.bladeRotation = 0.0;
	const maxon::Int32 blades = GetIntParameter(group, REDSHIFT_POSTEFFECTS_DOF_BLADE_COUNT, 0);
	if (blades > BLENDER_MOST_BLADES)
	{
		values.notes |= CAMERANOTE::BOKEH_BLADES;
	}
	else if (blades >= 3)
	{
		values.blades = blades;
		values.bladeRotation = BladeRotation(blades, GetFloatParameter(group, REDSHIFT_POSTEFFECTS_DOF_BLADE_ANGLE, 0.0) * maxon::PI2);
	}
	if (GetBoolParameter(group, REDSHIFT_POSTEFFECTS_DOF_BOKE_IMAGE_ENABLED, false))
		values.notes |= CAMERANOTE::BOKEH_IMAGE;
}

void ReadRedshiftDepthOfField(const cinema::BaseObject* camera, CameraValues& values)
{
	if (!camera)
		return;
	const cinema::BaseDocument* const doc = camera->GetDocument();
	if (!LegacyBokeh(doc))
	{
		// A new document: a Redshift camera's own Bokeh only (the tag and the video post do nothing there, measured).
		if (camera->GetType() == Orscamera)
			ReadRedshiftCameraBokeh(camera, values);
		return;
	}
	// A document whose Redshift still honours the tag: a Cinema 4D camera's RS Camera tag where its bokeh's "Override" is on (then
	// its "Enabled" decides), else the RS Post-Effects' bokeh; a Redshift camera's own Bokeh and an RS Camera tag on it do nothing.
	if (camera->GetType() != Orscamera)
	{
		const cinema::BaseTag* const tag = camera->GetTag(Trscamera);
		if (tag && GetBoolParameter(tag, REDSHIFT_POSTEFFECTS_DOF_OVERRIDE, false))
		{
			ReadPostEffectsBokeh(camera, tag, values);
			return;
		}
	}
	if (const cinema::BaseVideoPost* const post = FindPostEffects(doc))
		ReadPostEffectsBokeh(camera, post, values);
}

//----------------------------------------------------------------------------------------
// The effects after the exposure (ReadRedshiftEffects). Measured with Redshift 2027.0.0 in an OCIO document, where
// Redshift returns render-space values before the view (docs/reference/c4d-sdk.md, "The Redshift camera's effects", has
// every number).
//----------------------------------------------------------------------------------------

// RS Post-Effects, the video post, and its groups are drsposteffects.h's (REDSHIFT_POSTEFFECTS_...); the Redshift camera's own
// bloom, streak, flare and colour controls have the same numbers (measured, and orscamera.h says so), so one name serves both.
// The camera has a switch per group besides (RSCAMERAOBJECT_..._MODE): RSCAMERAOBJECT_SWITCH_MODE_GLOBAL "Render Settings" (the
// video post's), _OFF "Off", _ON "Override" (the camera's own). The numbers the measurements were made with:
static_assert(REDSHIFT_POSTEFFECTS_BLOOM_ENABLED == 12100 && REDSHIFT_POSTEFFECTS_BLOOM_TINT_1 == 12104 && REDSHIFT_POSTEFFECTS_FLARE_ENABLED == 12200 &&
	REDSHIFT_POSTEFFECTS_FLARE_INTENSITY == 12206 && REDSHIFT_POSTEFFECTS_FLARE_TINT_1 == 12207 && REDSHIFT_POSTEFFECTS_STREAK_ENABLED == 12300 &&
	REDSHIFT_POSTEFFECTS_STREAK_INTENSITY == 12306 && REDSHIFT_POSTEFFECTS_LUT_ENABLED == 12400 && REDSHIFT_POSTEFFECTS_COLORCONTROL_ENABLED == 12500 &&
	REDSHIFT_POSTEFFECTS_COLORCONTROL_CONTRAST == 12502, "the RS Post-Effects' ids moved");
static_assert(RSCAMERAOBJECT_BLOOM_MODE == 12110 && RSCAMERAOBJECT_FLARE_MODE == 12214 && RSCAMERAOBJECT_STREAK_MODE == 12307 &&
	RSCAMERAOBJECT_LUT_MODE == 12407 && RSCAMERAOBJECT_COLOR_CONTROLS_MODE == 12510 && RSCAMERAOBJECT_SWITCH_MODE_GLOBAL == 0 &&
	RSCAMERAOBJECT_SWITCH_MODE_OFF == 1 && RSCAMERAOBJECT_SWITCH_MODE_ON == 2 && RSCAMERAOBJECT_TONE_MAPPING_SATURATION == 7020 &&
	RSCAMERAOBJECT_TONE_MAPPING_BLACKS == 8304, "the Redshift camera's effect ids moved");

// The RS Post-Effects video post of the active render data, when it is there and switched on.
static const cinema::BaseVideoPost* FindPostEffects(const cinema::BaseDocument* doc)
{
	const cinema::RenderData* const renderData = doc ? doc->GetActiveRenderData() : nullptr;
	for (const cinema::BaseVideoPost* post = renderData ? FirstVideoPost(renderData) : nullptr; post; post = post->GetNext())
	{
		if (post->GetType() == VPrsposteffects)
			return post->GetBit(BIT_VPDISABLED) ? nullptr : post;
	}
	return nullptr;
}

// Where a group of post effects is read for @p camera: the camera's own (its group set to "Override"), the video post
// (a Cinema 4D camera, or a Redshift camera's group at "Render Settings") when its group is switched on there, or nowhere.
static const cinema::BaseList2D* GroupSource(const cinema::BaseObject* camera, const cinema::BaseVideoPost* post, maxon::Int32 mode, maxon::Int32 enabled)
{
	if (camera->GetType() == Orscamera)
	{
		const maxon::Int32 chosen = GetIntParameter(camera, mode, RSCAMERAOBJECT_SWITCH_MODE_GLOBAL);
		if (chosen == RSCAMERAOBJECT_SWITCH_MODE_OFF)
			return nullptr;
		if (chosen == RSCAMERAOBJECT_SWITCH_MODE_ON)
			return camera;
	}
	return post && GetBoolParameter(post, enabled, false) ? post : nullptr;
}

// Whether the parameter @p id of @p source, of Redshift's own file type (REDSHIFT_FILE_TYPE), names a file.
static maxon::Bool HasRedshiftFile(const cinema::BaseList2D* source, maxon::Int32 id)
{
	cinema::GeData data;
	return source->GetParameter(CreateDescID(cinema::DescLevel(id, REDSHIFT_FILE_TYPE, 0), cinema::DescLevel(REDSHIFT_FILE_PATH, cinema::DTYPE_STRING, 0)),
		data, cinema::DESCFLAGS_GET::NONE) && data.GetType() == cinema::DA_STRING && !data.GetString().IsEmpty();
}

// True when one of the @p count tint colours from @p first on is not white.
static maxon::Bool Tinted(const cinema::BaseList2D* source, maxon::Int32 first, maxon::Int32 count)
{
	for (maxon::Int32 i = 0; i < count; ++i)
	{
		const cinema::Vector tint = GetVectorParameter(source, first + i, cinema::Vector(1.0));
		if (maxon::Abs(tint.x - 1.0) > 1e-3 || maxon::Abs(tint.y - 1.0) > 1e-3 || maxon::Abs(tint.z - 1.0) > 1e-3)
			return true;
	}
	return false;
}

// Redshift's bloom, streak and flare as Blender's Glare node (look-alikes; docs/reference/blender.md, "Lens Glare", and
// docs/reference/c4d-sdk.md, "The Redshift camera's effects"). Redshift's threshold T is a soft knee: of a pixel x it
// blooms about 0.03 to 0.05 at 0.1 T, 0.35 at 0.4 T, 0.8 at T and 0.92 to 1 from 2 T on (a uniform field of 2 T is
// doubled). Blender's Glare with Smoothness 1 blooms x / (4 T') below 2 T' and 1 - T' / x above (measured on uniform
// pictures): with T' a quarter of T that is 0.1, 0.4, 0.75 and 0.875 at those points. Its bloom then adds 1.0 of a
// uniform field's light and 0.72 to 0.82 of a bright patch's where Redshift adds 1.0 and 0.92 to 0.96: the intensity
// is 1.2 times Redshift's. Redshift's streak adds 0.58 (3 streaks) and 0.78 (4) of the patch, Blender's Streaks
// (5 iterations) 0.74 and 0.98: 0.79 times.
static const maxon::Float64 GLARE_THRESHOLD_SHARE = 0.25;
static const maxon::Float64 GLARE_SMOOTHNESS = 1.0;
static const maxon::Float64 BLOOM_GAIN = 1.2;
static const maxon::Float64 STREAK_GAIN = 0.79;

maxon::Result<void> ReadRedshiftEffects(const cinema::BaseObject* camera, ImagerChain& chain, const RedshiftTranslation& which)
{
	iferr_scope;
	if (!camera || !which.all)
		return maxon::OK;
	const cinema::BaseDocument* const doc = camera->GetDocument();
	const cinema::BaseVideoPost* const post = FindPostEffects(doc);
	const maxon::Bool redshiftCamera = camera->GetType() == Orscamera;
	if (!redshiftCamera && !post)
		return maxon::OK;
	const maxon::String name = camera->GetName();

	if (redshiftCamera)
	{
		// The White Point (measured: before the tone mapping; grey keeps its brightness).
		const cinema::Vector white = GetVectorParameter(camera, RSCAMERAOBJECT_WHITE_POINT, cinema::Vector(1.0));
		if (which.whitePoint && (maxon::Abs(white.x - white.y) > 1e-4 || maxon::Abs(white.y - white.z) > 1e-4))
		{
			chain.AppendLayer("White Balance", IMAGERLAYER_SOURCE_BUILT, "Redshift White Point"_s, { { "White Point", { white.x, white.y, white.z }, nullptr } }) iferr_return;
		}
		// The vignetting (before the tone mapping).
		const maxon::Float64 vignetting = GetFloatParameter(camera, RSCAMERAOBJECT_VIGNETTING, 0.0);
		if (which.vignetting && vignetting > 0.0)
		{
			// Measured exact: cos(theta)^v, theta the angle of the pixel's ray to the camera's axis, the sensor's width spread
			// over the picture's width (whatever its aspect): "Lens Vignetting" takes the angle of view across the longer side.
			// It is the render settings' picture's: an IPR window of another shape shows more around that picture ("Fit
			// Window") and spreads the same angle over all of it, so it vignettes less there than the final frame.
			const cinema::RenderData* const renderData = doc ? doc->GetActiveRenderData() : nullptr;
			// (From the container: the parameter is a number with a fraction in 2027 and a whole one before; the container gives either.)
			const maxon::Float64 width = renderData ? renderData->GetDataInstanceRef().GetFloat(RDATA_XRES) : 0.0;
			const maxon::Float64 height = renderData ? renderData->GetDataInstanceRef().GetFloat(RDATA_YRES) : 0.0;
			const maxon::Float64 longer = width > 0.0 && height > width ? height / width : 1.0;
			const maxon::Float64 focal = GetFloatParameter(camera, RSCAMERAOBJECT_FOCAL_LENGTH, 36.0);
			const maxon::Float64 sensor = GetFloatParameter(camera, RSCAMERAOBJECT_APERTURE, 36.0);
			// (0.9273 radians is the view of a 36 mm sensor at 36 mm, for a camera whose focal length is not above 0.)
			const maxon::Float64 view = focal > 0.0 ? 2.0 * maxon::ATan(0.5 * sensor * longer / focal) : 0.9273;
			chain.AppendLayer("Lens Vignetting", IMAGERLAYER_SOURCE_BUILT, "Redshift Vignetting"_s, { { "Strength", { vignetting, 0, 0 }, nullptr },
				{ "Field of View", { view, 0, 0 }, nullptr } }) iferr_return;
		}
	}

	// Bloom, streak and flare (measured: after the exposure, before the tone mapping and the view).
	if (const cinema::BaseList2D* const bloom = which.bloom ? GroupSource(camera, post, RSCAMERAOBJECT_BLOOM_MODE, REDSHIFT_POSTEFFECTS_BLOOM_ENABLED) : nullptr)
	{
		chain.AppendLayer("Lens Glare", IMAGERLAYER_SOURCE_BUILT, "Redshift Bloom"_s, { { "Type", { 0, 0, 0 }, "Bloom" },
			{ "Threshold", { GetFloatParameter(bloom, REDSHIFT_POSTEFFECTS_BLOOM_THRESHOLD, 20.0) * GLARE_THRESHOLD_SHARE, 0, 0 }, nullptr }, { "Smoothness", { GLARE_SMOOTHNESS, 0, 0 }, nullptr },
			{ "Size", { 1.0, 0, 0 }, nullptr }, { "Intensity", { GetFloatParameter(bloom, REDSHIFT_POSTEFFECTS_BLOOM_INTENSITY, 1.0) * BLOOM_GAIN, 0, 0 }, nullptr } }) iferr_return;
		if (Tinted(bloom, REDSHIFT_POSTEFFECTS_BLOOM_TINT_1, 5))
		{
			chain.notes.Append(FormatString("Camera \"@\": the tint of Redshift's bloom is not translated.", name)) iferr_return;
		}
	}
	if (const cinema::BaseList2D* const streak = which.streak ? GroupSource(camera, post, RSCAMERAOBJECT_STREAK_MODE, REDSHIFT_POSTEFFECTS_STREAK_ENABLED) : nullptr)
	{
		chain.AppendLayer("Lens Glare", IMAGERLAYER_SOURCE_BUILT, "Redshift Streak"_s, { { "Type", { 0, 0, 0 }, "Streaks" },
			{ "Threshold", { GetFloatParameter(streak, REDSHIFT_POSTEFFECTS_STREAK_THRESHOLD, 20.0) * GLARE_THRESHOLD_SHARE, 0, 0 }, nullptr }, { "Smoothness", { GLARE_SMOOTHNESS, 0, 0 }, nullptr },
			{ "Streaks", { maxon::Float64(GetIntParameter(streak, REDSHIFT_POSTEFFECTS_STREAK_NUMBER, 3)), 0, 0 }, nullptr },
			{ "Streaks Angle", { GetFloatParameter(streak, REDSHIFT_POSTEFFECTS_STREAK_ANGLE, 0.349), 0, 0 }, nullptr },
			{ "Iterations", { 5.0, 0, 0 }, nullptr },
			{ "Intensity", { GetFloatParameter(streak, REDSHIFT_POSTEFFECTS_STREAK_INTENSITY, 1.0) * STREAK_GAIN, 0, 0 }, nullptr } }) iferr_return;
		if (maxon::Abs(GetFloatParameter(streak, REDSHIFT_POSTEFFECTS_STREAK_TAIL, 0.5) - 0.5) > 1e-3)
		{
			chain.notes.Append(FormatString("Camera \"@\": the tail of Redshift's streak is not translated.", name)) iferr_return;
		}
		// (What a new one holds is in no header: said whenever it acts, as the colour controls' curves are.)
		chain.notes.Append(FormatString("Camera \"@\": the softness of Redshift's streak is not translated (where it was changed).", name)) iferr_return;
	}
	if (const cinema::BaseList2D* const flare = which.flare ? GroupSource(camera, post, RSCAMERAOBJECT_FLARE_MODE, REDSHIFT_POSTEFFECTS_FLARE_ENABLED) : nullptr)
	{
		// Not measured against Redshift: its flare gives a picture of NaN in every pixel to RenderDocument (2027.0.0).
		chain.AppendLayer("Lens Glare", IMAGERLAYER_SOURCE_BUILT, "Redshift Flare"_s, { { "Type", { 0, 0, 0 }, "Ghosts" },
			{ "Threshold", { GetFloatParameter(flare, REDSHIFT_POSTEFFECTS_FLARE_THRESHOLD, 20.0) * GLARE_THRESHOLD_SHARE, 0, 0 }, nullptr }, { "Smoothness", { GLARE_SMOOTHNESS, 0, 0 }, nullptr },
			{ "Intensity", { GetFloatParameter(flare, REDSHIFT_POSTEFFECTS_FLARE_INTENSITY, 0.2), 0, 0 }, nullptr } }) iferr_return;
		if (Tinted(flare, REDSHIFT_POSTEFFECTS_FLARE_TINT_1, 6))
		{
			chain.notes.Append(FormatString("Camera \"@\": the tint of Redshift's flare is not translated.", name)) iferr_return;
		}
		chain.notes.Append(FormatString("Camera \"@\": the Softness, Chromatic, Size and Halo of Redshift's flare are not translated (where they were changed).", name)) iferr_return;
	}

	// The tone mapping and the saturation it carries (a Redshift camera's; the saturation does nothing without it, measured).
	if (which.toneMapping && redshiftCamera && GetBoolParameter(camera, RSCAMERAOBJECT_TONE_MAPPING_ENABLED, false))
	{
		chain.AppendLayer("Tone Mapping", IMAGERLAYER_SOURCE_BUILT, "Redshift Tone Mapping"_s, {
			{ "Highlights", { GetFloatParameter(camera, RSCAMERAOBJECT_TONE_MAPPING_HIGHLIGHTS, 0.2), 0, 0 }, nullptr },
			{ "Desaturate Highlights", { GetBoolParameter(camera, RSCAMERAOBJECT_TONE_MAPPING_DESATURATE_HIGHLIGHTS, true) ? 1.0 : 0.0, 0, 0 }, nullptr },
			{ "Saturation", { GetFloatParameter(camera, RSCAMERAOBJECT_TONE_MAPPING_SATURATION, 0.0), 0, 0 }, nullptr } }) iferr_return;
		if (GetFloatParameter(camera, RSCAMERAOBJECT_TONE_MAPPING_BLACKS, 0.0) > 0.0)
		{
			chain.notes.Append(FormatString("Camera \"@\": the Blacks of Redshift's tone mapping are not translated.", name)) iferr_return;
		}
	}

	// The colour controls act after the view (measured: they clip at the view's brightest), so only their exposure is
	// translated, before the view (within 5 % of Redshift from 0.01 to 2, exact at 0.18); a Redshift camera has none of it.
	if (const cinema::BaseList2D* const controls = which.colorControls ? GroupSource(camera, post, RSCAMERAOBJECT_COLOR_CONTROLS_MODE, REDSHIFT_POSTEFFECTS_COLORCONTROL_ENABLED) : nullptr)
	{
		const maxon::Float64 stops = controls == post && !redshiftCamera ? GetFloatParameter(post, REDSHIFT_POSTEFFECTS_COLORCONTROL_EXPOSURE, 0.0) : 0.0;
		if (stops != 0.0)
		{
			chain.AppendLayer("CompositorNodeExposure", IMAGERLAYER_SOURCE_NODE, "Redshift Color Controls Exposure"_s, { { "Exposure", { stops, 0, 0 }, nullptr } }) iferr_return;
		}
		if (GetFloatParameter(controls, REDSHIFT_POSTEFFECTS_COLORCONTROL_CONTRAST, 0.0) != 0.0)
		{
			chain.notes.Append(FormatString("Camera \"@\": the contrast of Redshift's color controls is not translated.", name)) iferr_return;
		}
		chain.notes.Append(FormatString("Camera \"@\": the curves of Redshift's color controls are not translated (where they were changed).", name)) iferr_return;
	}

	// The LUT (measured: after the view; Blender's compositor has no LUT node in 5.0 to 5.3, so it is left out). It has no switch
	// of its own: named whenever the translation is on.
	if (GroupSource(camera, post, RSCAMERAOBJECT_LUT_MODE, REDSHIFT_POSTEFFECTS_LUT_ENABLED))
	{
		chain.notes.Append(FormatString("Camera \"@\": Redshift's LUT is not translated.", name)) iferr_return;
	}

	// The lens distortion and the camera's background, which have no switch of their own either: named where they hold something
	// (an image; a background colour that is not black).
	const maxon::Bool distorted = redshiftCamera
		? GetBoolParameter(camera, RSCAMERAOBJECT_LENS_DISTORTION_ENABLED, false) && HasRedshiftFile(camera, RSCAMERAOBJECT_LENS_DISTORTION_IMAGE)
		: GetBoolParameter(post, REDSHIFT_POSTEFFECTS_DISTORTION_ENABLED, false) && HasRedshiftFile(post, REDSHIFT_POSTEFFECTS_DISTORTION_IMAGE);
	if (distorted)
	{
		chain.notes.Append(FormatString("Camera \"@\": Redshift's lens distortion is not translated.", name)) iferr_return;
	}
	if (const cinema::BaseList2D* const background = GroupSource(camera, post, RSCAMERAOBJECT_BACKGROUND_MODE, REDSHIFT_POSTEFFECTS_BACKGROUND_ENABLED))
	{
		const maxon::Bool own = background->GetType() == Orscamera;
		const maxon::Int32 image = own ? maxon::Int32(RSCAMERAOBJECT_BACKGROUND_IMAGE) : maxon::Int32(REDSHIFT_POSTEFFECTS_BACKGROUND_IMAGE);
		const maxon::Int32 colour = own ? maxon::Int32(RSCAMERAOBJECT_BACKGROUND_COLOR) : maxon::Int32(REDSHIFT_POSTEFFECTS_BACKGROUND_COLOR);
		if (HasRedshiftFile(background, image) || GetVectorParameter(background, colour, cinema::Vector(0.0)).GetLength() > 1e-4)
		{
			chain.notes.Append(FormatString("Camera \"@\": Redshift's camera background is not translated; the world is seen behind the scene.", name)) iferr_return;
		}
	}
	return maxon::OK;
}

} // namespace cyclesrender
