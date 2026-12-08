// SPDX-License-Identifier: Apache-2.0
// The Octane Camera tag's Imager and thin lens (octane_camera.h). The measurements behind every number here are in
// docs/reference/c4d-sdk.md, "Octane", "The Camera tag's Imager and thin lens" (internal/p/probe_imager.py, probe_clip.py,
// probe_dof.py).

#include "c4d.h"
#include "ocamera.h"

#include "camera_export.h"
#include "octane_camera.h"
#include "octane_ids.h"
#include "parameters.h"

namespace cyclesrender
{

namespace
{

// The lens is Blender's thin lens of the tag's "F-stop" (measured: the same blur within 1 % at 30 pixels, at focal lengths of 50, 100
// and 200 mm). Octane keeps the tag's "Aperture" (the lens's radius in centimetres) in step with it: a value written is turned into
// an f-number with the tag's own focal length (hidden, 1542: 35 mm in a new tag; 0.5 gives 3.5), and when the tag is evaluated the
// aperture becomes the camera's focal length over twice that f-number (1.43 at 100 mm, read back in the export). Where the F-stop is
// 0 (an older tag) the f-number is worked out from the aperture and the camera's focal length the same way.
const maxon::Float64 MILLIMETRES_PER_CENTIMETRE = 10.0;
// Blender's most blades (rna_camera.cc: aperture_blades 0 to 16).
const maxon::Int32 BLENDER_MOST_BLADES = 16;

// A number of the tag: through GetParameter, else from its container. The tag's description hides some of its parameters (the focal
// depth, measured: a new tag's dump has no 1418), and GetParameter then answers nothing for them.
maxon::Float64 TagFloat(const cinema::BaseTag* tag, maxon::Int32 id, maxon::Float64 fallback)
{
	const cinema::GeData data = GetParameterData(tag, id);
	if (data.GetType() == cinema::DA_REAL)
		return data.GetFloat();
	const cinema::BaseContainer* const bc = tag ? tag->GetDataInstance() : nullptr;
	return bc ? bc->GetFloat(id, fallback) : fallback;
}

const cinema::BaseTag* FindOctaneCameraTag(const cinema::BaseObject* camera)
{
	return camera ? camera->GetTag(OCTANE_CAMERA_TAG) : nullptr;
}

// Blender's turn (radians) of a polygon of @p sides for Octane's "Bokeh rotation" @p turns: Octane's polygon stands a quarter turn
// and half a side against Blender's and turns the other way (measured with 3 to 8 sides: the polygons' phases agree within 1.9
// degrees), kept within half a side either way.
maxon::Float64 BladeRotation(maxon::Int32 sides, maxon::Float64 turns)
{
	const maxon::Float64 step = maxon::PI2 / maxon::Float64(sides);
	maxon::Float64 rotation = -maxon::PI2 * turns + maxon::PI05 + maxon::PI / maxon::Float64(sides);
	rotation = maxon::FMod(rotation, step);
	if (rotation > step * 0.5)
		rotation -= step;
	if (rotation < -step * 0.5)
		rotation += step;
	return rotation;
}

// Whether the camera's own projection is the one ReadOctaneDepthOfField is asked for: perspective, not spherical (CameraValues::Read
// reads depth of field for a perspective view only).
maxon::Bool IsPerspective(const cinema::BaseObject* camera)
{
	return GetIntParameter(camera, CAMERA_PROJECTION, Pperspective) == Pperspective && !GetBoolParameter(camera, CAMERAOBJECT_SPC_ENABLE, false);
}

// The tag's thin lens that renders a depth of field: camera type Thinlens, not orthographic, an aperture above 0.
maxon::Bool HasThinLens(const cinema::BaseTag* tag)
{
	return tag && GetIntParameter(tag, OCTCAM_TYPE, OCTCAM_TYPE_THINLENS) == OCTCAM_TYPE_THINLENS && !GetBoolParameter(tag, OCTCAM_ORTHOGRAPHIC, false) &&
		GetFloatParameter(tag, OCTCAM_APERTURE, 0.0) > 0.0;
}

} // namespace

OctaneImager ReadOctaneImager(const cinema::BaseObject* camera)
{
	OctaneImager imager;
	const cinema::BaseTag* const tag = FindOctaneCameraTag(camera);
	if (!tag || !GetBoolParameter(tag, OCTCAM_IMAGER, false))
		return imager;
	// Held to the ranges of the tag's description (a value set by script beyond them is taken at the end).
	imager.exposure = maxon::ClampValue(GetFloatParameter(tag, OCTCAM_EXPOSURE, 1.0), 0.001, 4096.0);
	imager.color.saturation = maxon::ClampValue(GetFloatParameter(tag, OCTCAM_SATURATION, 1.0), 0.0, 4.0);
	imager.color.clipToWhite = maxon::Clamp01(GetFloatParameter(tag, OCTCAM_CLIP_TO_WHITE, 0.0));
	imager.color.gamma = maxon::ClampValue(GetFloatParameter(tag, OCTCAM_GAMMA, 1.0), 0.1, 32.0);
	return imager;
}

void ReadOctaneDepthOfField(const cinema::BaseObject* camera, CameraValues& values)
{
	const cinema::BaseTag* const tag = FindOctaneCameraTag(camera);
	if (!HasThinLens(tag))
		return;
	// A Redshift depth of field read before is replaced, and what it named with it.
	values.notes &= ~(CAMERANOTE::BOKEH_IMAGE | CAMERANOTE::BOKEH_ABERRATION | CAMERANOTE::BOKEH_AUTO_FOCUS | CAMERANOTE::BOKEH_BLADES |
		CAMERANOTE::BOKEH_POWER);
	const maxon::Float64 aperture = GetFloatParameter(tag, OCTCAM_APERTURE, 0.0);
	maxon::Float64 fStop = TagFloat(tag, OCTCAM_FSTOP, 0.0);
	if (fStop <= 0.0)
		fStop = values.focalLength / (MILLIMETRES_PER_CENTIMETRE * 2.0 * aperture);
	// "Aperture aspect ratio" a stretches Octane's bokeh upright by a (measured: 2 gives a blur of 48.5 pixels' mean radius and
	// a width over height of 0.496 where a round one is 30.7; Cycles with the ratio a and the f-number over a: 48.0 and 0.504).
	const maxon::Float64 aspect = maxon::ClampValue(GetFloatParameter(tag, OCTCAM_APERTURE_ASPECT, 1.0), 0.1, 10.0);
	values.dof = CAMERADOF::ON;
	values.fStop = fStop / aspect;
	values.ratio = aspect;
	// "Focal depth" along the view axis; with "Auto focus" (on in a new tag) the surface at the picture's middle, where there is one.
	values.focusDistance = maxon::Max(TagFloat(tag, OCTCAM_FOCAL_DEPTH, values.focusDistance), 0.0);
	values.autoFocus = GetBoolParameter(tag, OCTCAM_AUTO_FOCUS, true);
	values.blades = 0;
	values.bladeRotation = 0.0;
	// The bokeh: round at a roundedness of 1 (a new tag's, whatever the side count), the polygon at 0 (inside the round one, as
	// Blender's: a hexagon's mean radius 27.96 pixels against Blender's 27.78). Between them Octane rounds the polygon off (its
	// six-fold strength 0.12 at 0.25, 0.07 at 0.5, 0.03 at 0.75 against 0.18 at 0): taken as the polygon below 0.5, named.
	const maxon::Float64 roundness = maxon::Clamp01(GetFloatParameter(tag, OCTCAM_BOKEH_ROUNDNESS, 1.0));
	if (roundness > 1e-6 && roundness < 1.0 - 1e-6)
		values.notes |= CAMERANOTE::OCTANE_ROUNDNESS;
	if (roundness < 0.5)
	{
		const maxon::Int32 sides = GetIntParameter(tag, OCTCAM_BOKEH_SIDES, 6);
		if (sides >= 3 && sides <= BLENDER_MOST_BLADES)
		{
			values.blades = sides;
			values.bladeRotation = BladeRotation(sides, GetFloatParameter(tag, OCTCAM_BOKEH_ROTATION, 0.0));
		}
		else
		{
			values.notes |= CAMERANOTE::OCTANE_SIDES;
		}
	}
	// "Aperture edge" weights the bokeh's rim (2: a mean radius 1.12 times the even disc's, 0.5: 0.84): Blender's is even.
	if (maxon::Abs(GetFloatParameter(tag, OCTCAM_APERTURE_EDGE, 1.0) - 1.0) > 1e-4)
		values.notes |= CAMERANOTE::OCTANE_EDGE;
}

maxon::Bool IsOctaneThinLensTranslated(const cinema::BaseObject* camera)
{
	return camera && IsPerspective(camera) && HasThinLens(FindOctaneCameraTag(camera));
}

} // namespace cyclesrender
