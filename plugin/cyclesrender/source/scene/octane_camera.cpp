// SPDX-License-Identifier: Apache-2.0
// The Octane Camera tag's Imager, post processing and thin lens (octane_camera.h). The measurements behind every number here are
// in docs/reference/c4d-sdk.md, "Octane", "The Camera tag's Imager and thin lens" and "The Camera tag's post processing".

#include "c4d.h"
#include "drendersettings.h"
#include "ocamera.h"

#include "camera_export.h"
#include "imager_export.h"
#include "octane_camera.h"
#include "octane_ids.h"
#include "parameters.h"
#include "tcyclescamera.h"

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

// The Octane Camera tag on @p camera, or nullptr (without the tag, without a camera, without Octane).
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

// Whether the tag's camera is the Universal camera in its mode Thinlens (0.5.0): its thin lens renders as the Thinlens camera's
// (measured: an aperture of 1 blurs the same balls 30.94 pixels where the Thinlens camera blurs them 30.86).
maxon::Bool IsUniversalThinLens(const cinema::BaseTag* tag)
{
	return tag && GetIntParameter(tag, OCTCAM_TYPE, OCTCAM_TYPE_THINLENS) == OCTCAM_TYPE_UNIVERSAL &&
		GetIntParameter(tag, OCTCAM_UNIVERSAL_MODE, OCTCAM_UNIVERSAL_THINLENS) == OCTCAM_UNIVERSAL_THINLENS;
}

// The tag's thin lens that renders a depth of field: camera type Thinlens, not orthographic, or the Universal camera in its mode
// Thinlens (0.5.0), with an aperture above 0.
maxon::Bool HasThinLens(const cinema::BaseTag* tag)
{
	if (!tag || GetFloatParameter(tag, OCTCAM_APERTURE, 0.0) <= 0.0)
		return false;
	if (IsUniversalThinLens(tag))
		return true;
	return GetIntParameter(tag, OCTCAM_TYPE, OCTCAM_TYPE_THINLENS) == OCTCAM_TYPE_THINLENS && !GetBoolParameter(tag, OCTCAM_ORTHOGRAPHIC, false);
}

// The post processing's fit (0.4.0; docs/reference/c4d-sdk.md, "The Camera tag's post processing"). Octane's bloom and glare
// powers start at 0.001, which is taken as off.
const maxon::Float64 LEAST_POWER = 0.001 + 1e-9;
// Bloom: the halo falls as 1 / r^2 in pixels to about 320 pixels times the spread's end (0.1: to 48 pixels, 0.03: to 16; the
// picture's size changes nothing in pixels) and grows with the light (cutoff subtracted), Blender's linear bloom ("Linear") as far
// as its Size over the shorter side lets it; 0.006 of it per unit of power (the halo between 8 and 64 pixels from the light 0.96
// to 1.06 times Octane's on pictures of 256 and 512 pixels, 0.99 to 1.12 for a disc of 8 pixels' radius at 20 and 50 with and
// without a cutoff of 10, 1.1 to 1.6 on a picture of 128 pixels).
const maxon::Float64 BLOOM_REACH = 320.0;
const maxon::Float64 BLOOM_GAIN = 0.006;
// Glare: Blender's streaks of a fade of 0.96 at 5 iterations, 0.0031 per unit of power for 3 rays, (3 / n)^0.25 for n (6 and 8 rays
// measured 0.79 and 0.80 times 3 rays' light per arm).
const maxon::Float64 GLARE_FADE = 0.96;
const maxon::Float64 GLARE_GAIN = 0.0031;
const maxon::Float64 GLARE_RAYS_EXPONENT = 0.25;
const maxon::Int32 GLARE_ITERATIONS = 5;
const maxon::Int32 MOST_RAYS = 8;				// Blender's 16 streaks at most, two per ray
// Without "Scale with film" both are 1.31 (bloom) and 1.32 (glare) times as bright, in pixels the same.
const maxon::Float64 BLOOM_NO_FILM = 1.31;
const maxon::Float64 GLARE_NO_FILM = 1.32;
// Chromatic aberration: Blender's dispersion 0.5 i^2 for Octane's intensity i (0.5 at 1 and 0.12 at 0.5 fitted).
const maxon::Float64 DISPERSION_PER_INTENSITY = 0.5;
// The tag's defaults (a new tag, dumped).
const maxon::Float64 DEFAULT_GLARE_BLUR = 0.001;
const maxon::Float64 DEFAULT_SPREAD_START = 0.0001;

// "a", "a and b", "a, b and c".
maxon::String Listed(const maxon::BaseArray<maxon::String>& items)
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

// The shorter side of the picture the document renders (its render data; 1080 without one).
maxon::Float64 ShorterSide(const cinema::BaseObject* camera)
{
	const cinema::BaseDocument* const doc = camera ? camera->GetDocument() : nullptr;
	const cinema::RenderData* const renderData = doc ? doc->GetActiveRenderData() : nullptr;
	// (From the container: the parameter is a number with a fraction in 2027 and a whole one before; the container gives either.)
	const maxon::Float64 width = renderData ? renderData->GetDataInstanceRef().GetFloat(RDATA_XRES) : 0.0;
	const maxon::Float64 height = renderData ? renderData->GetDataInstanceRef().GetFloat(RDATA_YRES) : 0.0;
	const maxon::Float64 shorter = maxon::Min(width, height);
	return shorter >= 1.0 ? shorter : 1080.0;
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
	imager.color.vignetting = maxon::Clamp01(GetFloatParameter(tag, OCTCAM_VIGNETTING, 0.0));
	imager.color.whitePoint = GetVectorParameter(tag, OCTCAM_WHITE_POINT, cinema::Vector(1.0));
	imager.color.saturation = maxon::ClampValue(GetFloatParameter(tag, OCTCAM_SATURATION, 1.0), 0.0, 4.0);
	imager.color.highlightCompression = maxon::Clamp01(GetFloatParameter(tag, OCTCAM_HIGHLIGHT_COMPRESSION, 0.0));
	imager.color.clipToWhite = maxon::Clamp01(GetFloatParameter(tag, OCTCAM_CLIP_TO_WHITE, 0.0));
	imager.color.gamma = maxon::ClampValue(GetFloatParameter(tag, OCTCAM_GAMMA, 1.0), 0.1, 32.0);
	return imager;
}

maxon::Result<void> ReadOctanePost(const cinema::BaseObject* camera, ImagerChain& chain)
{
	iferr_scope;
	const cinema::BaseTag* const tag = FindOctaneCameraTag(camera);
	if (!tag || !GetBoolParameter(tag, OCTCAM_POST, false))
		return maxon::OK;
	// Octane's cutoff takes away that much of every pixel's brightness before it blooms or glares (a disc of 20 at a cutoff of 10
	// adds 0.46 of its light without one, of 50 0.77; measured on the luminance: a colour of 20 x (1, 0.25, 0.25) adds nothing),
	// Blender's threshold that much of its largest channel.
	const maxon::Float64 cutoff = maxon::Max(GetFloatParameter(tag, OCTCAM_POST_CUTOFF, 0.0), 0.0);
	const maxon::Bool film = GetBoolParameter(tag, OCTCAM_SCALE_WITH_FILM, true);
	const maxon::Float64 spreadEnd = maxon::ClampValue(GetFloatParameter(tag, OCTCAM_SPREAD_END, 1.0), 0.001, 1.0);
	maxon::BaseArray<maxon::String> missing;

	const maxon::Float64 bloom = GetFloatParameter(tag, OCTCAM_BLOOM, 1.0);
	if (bloom > LEAST_POWER)
	{
		// The whole number of halvings Blender's bloom makes at that reach, as a Size that names it exactly: the fit was measured
		// with those, and the layer's bloom lies between two of them at any other Size (imager_built.cpp, BuildLensGlare).
		const maxon::Float64 shorter = maxon::Max(maxon::Float64(ShorterSide(camera)), 1.0);
		const maxon::Float64 reach = maxon::ClampValue(BLOOM_REACH * spreadEnd, 1.0, shorter);
		const maxon::Float64 size = maxon::Pow(2.0, maxon::Floor(maxon::Log2(reach)) - maxon::Floor(maxon::Log2(shorter)));
		chain.AppendLayer("Lens Glare", IMAGERLAYER_SOURCE_BUILT, "Octane Bloom"_s, { { "Type", { 0, 0, 0 }, "Bloom" },
			{ "Threshold", { cutoff, 0, 0 }, nullptr }, { "Smoothness", { 0.0, 0, 0 }, nullptr }, { "Size", { size, 0, 0 }, nullptr },
			{ "Intensity", { bloom * BLOOM_GAIN * (film ? 1.0 : BLOOM_NO_FILM), 0, 0 }, nullptr }, { "Linear", { 1.0, 0, 0 }, nullptr } }) iferr_return;
	}
	const maxon::Float64 glare = GetFloatParameter(tag, OCTCAM_GLARE, 0.1);
	if (glare > LEAST_POWER)
	{
		// Octane's n rays are n lines through the light (2 n arms) at its angle + 90 degrees + k 180 / n (measured with 3, 6 and 8
		// rays at 15, 20 and 30 degrees); Blender's streaks are arms, at its angle + k 360 / (2 n).
		const maxon::Int32 rays = maxon::ClampValue(GetIntParameter(tag, OCTCAM_GLARE_RAYS, 3), maxon::Int32(1), MOST_RAYS);
		if (GetIntParameter(tag, OCTCAM_GLARE_RAYS, 3) > MOST_RAYS)
		{
			missing.Append(FormatString("glare of @ rays (rendered with @)", GetIntParameter(tag, OCTCAM_GLARE_RAYS, 3), MOST_RAYS)) iferr_return;
		}
		const maxon::Float64 angle = maxon::DegToRad(GetFloatParameter(tag, OCTCAM_GLARE_ANGLE, 15.0) + 90.0);
		const maxon::Float64 gain = GLARE_GAIN * maxon::Pow(3.0 / maxon::Float64(rays), GLARE_RAYS_EXPONENT) * (film ? 1.0 : GLARE_NO_FILM);
		chain.AppendLayer("Lens Glare", IMAGERLAYER_SOURCE_BUILT, "Octane Glare"_s, { { "Type", { 0, 0, 0 }, "Streaks" },
			{ "Threshold", { cutoff, 0, 0 }, nullptr }, { "Smoothness", { 0.0, 0, 0 }, nullptr },
			{ "Streaks", { maxon::Float64(2 * rays), 0, 0 }, nullptr }, { "Streaks Angle", { angle, 0, 0 }, nullptr },
			{ "Iterations", { maxon::Float64(GLARE_ITERATIONS), 0, 0 }, nullptr }, { "Fade", { GLARE_FADE, 0, 0 }, nullptr },
			{ "Intensity", { glare * gain, 0, 0 }, nullptr } }) iferr_return;
		// The blur widens Octane's rays (0.1: 9 pixels across at half height where the default's are 3.5) and dims them.
		if (maxon::Abs(GetFloatParameter(tag, OCTCAM_GLARE_BLUR, DEFAULT_GLARE_BLUR) - DEFAULT_GLARE_BLUR) > 1e-5)
		{
			missing.Append("glare blur"_s) iferr_return;
		}
		// The spread's end shortens Octane's rays too (0.1: gone beyond 80 pixels); Blender's streaks keep their length.
		if (spreadEnd < 1.0 - 1e-6)
		{
			missing.Append("spread end on the glare"_s) iferr_return;
		}
	}
	// The spectral colours: rings of the rainbow along the halo and the rays, their phase the shift (period 4: 2 and 6 the same).
	// Blender's Color Modulation tints streaks otherwise (at 0.5 half the colour spread of Octane's spectral 0.5; at 1 it gives
	// negative channels): not used.
	if ((bloom > LEAST_POWER || glare > LEAST_POWER) && GetFloatParameter(tag, OCTCAM_SPECTRAL_INTENSITY, 0.0) > 0.0)
	{
		missing.Append("spectral colours"_s) iferr_return;
	}
	// The spread's start brightens the halo where it is larger (0.001: 1.31 times), as "Scale with film" off does.
	if ((bloom > LEAST_POWER || glare > LEAST_POWER) && maxon::Abs(GetFloatParameter(tag, OCTCAM_SPREAD_START, DEFAULT_SPREAD_START) - DEFAULT_SPREAD_START) > 1e-7)
	{
		missing.Append("spread start"_s) iferr_return;
	}

	const maxon::Float64 intensity = maxon::Clamp01(GetFloatParameter(tag, OCTCAM_CHROMATIC_ABERRATION, 0.0));
	if (intensity > 0.0)
	{
		chain.AppendLayer("Lens Chromatic Aberration", IMAGERLAYER_SOURCE_BUILT, "Octane Chromatic Aberration"_s, {
			{ "Dispersion", { DISPERSION_PER_INTENSITY * intensity * intensity, 0, 0 }, nullptr }, { "Red Outside", { 1.0, 0, 0 }, nullptr } }) iferr_return;
	}
	if (missing.IsPopulated())
	{
		chain.notes.Append(FormatString("Camera \"@\": its Octane Camera tag's post processing's @ @ not translated.", camera->GetName(), Listed(missing),
			missing.GetCount() == 1 ? "is"_s : "are"_s)) iferr_return;
	}
	return maxon::OK;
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
	// The Universal camera's aperture shape (0.5.0): "Circular" is round whatever the blades and roundedness (measured: 6 blades at a
	// roundedness of 0 blur 30.83 pixels, the round 30.86), "Polygonal" the thin lens's bokeh below (a hexagon 28.03 against the
	// Thinlens camera's 27.95); "Notched" and "Custom" render round here (named by scene/octane_notes.cpp).
	const maxon::Bool universal = IsUniversalThinLens(tag);
	const maxon::Int32 shape = universal ? GetIntParameter(tag, OCTCAM_APERTURE_SHAPE, OCTCAM_SHAPE_CIRCULAR) : OCTCAM_SHAPE_POLYGONAL;
	// The bokeh: round at a roundedness of 1 (a new tag's, whatever the side count), the polygon at 0 (inside the round one, as
	// Blender's: a hexagon's mean radius 27.96 pixels against Blender's 27.78). Between them Octane rounds the polygon off (its
	// six-fold strength 0.12 at 0.25, 0.07 at 0.5, 0.03 at 0.75 against 0.18 at 0): taken as the polygon below 0.5, named.
	const maxon::Float64 roundness = shape == OCTCAM_SHAPE_POLYGONAL ? maxon::Clamp01(GetFloatParameter(tag, OCTCAM_BOKEH_ROUNDNESS, 1.0)) : 1.0;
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
