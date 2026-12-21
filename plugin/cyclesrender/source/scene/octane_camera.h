// SPDX-License-Identifier: Apache-2.0
// What the Octane Camera tag on the camera a render looks through does to the picture, read so that Blender's picture gets the
// same (0.4.0): its Imager (exposure, vignetting, white point, saturation, highlight compression, clip to white,
// gamma), its post processing (bloom, glare, chromatic aberration) and its thin lens's depth of field. Every rule is measured
// against Octane's own render (docs/reference/c4d-sdk.md, "Octane", "The Camera tag's Imager and thin lens" and "The Camera tag's
// post processing"). The plugin knows Octane by ids only (scene/octane_ids.h): without Octane no tag is found and nothing here
// acts.

#ifndef CYCLESRENDER_OCTANE_CAMERA_H__
#define CYCLESRENDER_OCTANE_CAMERA_H__

#include "c4d.h"

namespace cyclesrender
{

//----------------------------------------------------------------------------------------
/// The Octane Imager's corrections after its exposure and post processing, in the order Octane applies them to the linear
/// Rec.709 picture (measured in pairs): vignetting, white point, saturation, highlight compression, clip to white,
/// then negative channels held at 0, then gamma; Octane's sRGB response comes after them, as Cinema 4D's view does after the
/// plugin's picture. Built of Blender's compositor nodes by BuildOctaneImager (scene/imager_built.cpp), in linear Rec.709
/// whatever the space Blender calculates in.
///
///   vignetting v   every pixel times 1 - v |(u, v)| / sqrt 2, u and v the pixel's place from the middle in half the picture's
///                  width and height (0 in the middle, 0 at a corner at v = 1; the lens and the aspect change nothing; v held
///                  to 1 as the tag holds it; within 0.007 of Octane's profiles)
///   white point W  Bradford's chromatic adaptation of W to white in linear Rec.709, scaled so that W keeps its luminance (a
///                  grey white point changes nothing; within 0.0009 for four white points on 12 colours)
///   saturation s   every channel L + s (c - L), L the Rec.709 luminance; nothing held at 0 yet (exact: within 0.004)
///   highlight compression h  every channel 1 - (1 - k c)^(1 / k), k = 1 - 0.9 h, below c = 1 / k and 1 above it (441 channels
///                  of h 0.25 to 1 and c 0.05 to 4 within 0.003, but a small channel beside a very bright one: 0.007; above 1 / k
///                  Octane's own goes on above 1, seen only through clip to white: not fitted)
///   clip to white w  a colour with a channel below 0 moves towards L until it is 0 (luminance kept), by w; then one whose
///                  largest channel m passes 1 becomes (1 - w) c + w ((1 - t) c / m + t), t = min(t_L, t_n): t_L keeps the
///                  luminance, t_n lifts the smallest channel n by 0.425 (m - 1) (fitted to 84 colours: within 0.006 at w = 1
///                  for m up to 1.6, 0.013 up to 2.8, 0.019 at w = 0.5)
///   gamma g        on the sRGB-encoded value: decode(encode(x)^(1 / g)) (within 0.0025; the Cycles Camera tag's Color tab
///                  raises the linear value, x^(1 / g), which is up to 0.017 off Octane's)
//----------------------------------------------------------------------------------------
struct OctaneImagerColor
{
	maxon::Float64 vignetting = 0.0;							///< 0 to 1
	cinema::Vector whitePoint = cinema::Vector(1.0);	///< linear Rec.709, as the tag holds it
	maxon::Float64 saturation = 1.0;							///< 0 to 4
	maxon::Float64 highlightCompression = 0.0;		///< 0 to 1
	maxon::Float64 clipToWhite = 0.0;							///< 0 to 1
	maxon::Float64 gamma = 1.0;										///< 0.1 to 32

	/// True when the white point is a grey (of any brightness): then it changes nothing (measured).
	maxon::Bool IsWhiteNeutral() const
	{
		return maxon::Abs(whitePoint.x - whitePoint.y) < 1e-6 && maxon::Abs(whitePoint.y - whitePoint.z) < 1e-6 && whitePoint.x > 0.0;
	}
	/// True when nothing changes: no node is made then.
	maxon::Bool IsNeutral() const
	{
		return vignetting == 0.0 && IsWhiteNeutral() && saturation == 1.0 && highlightCompression == 0.0 && clipToWhite == 0.0 && gamma == 1.0;
	}
};

/// The Octane Camera tag's Imager as it counts: neutral without the tag or with its Imager off (measured: off, none of its values
/// counts).
struct OctaneImager
{
	maxon::Float64 exposure = 1.0;			///< a factor on the linear picture (measured exact), 0.001 to 4096
	OctaneImagerColor color;
};

/// Reads the Imager of the Octane Camera tag on @p camera (any camera; nullptr gives the neutral one).
OctaneImager ReadOctaneImager(const cinema::BaseObject* camera);

struct CameraValues;
struct ImagerChain;

//----------------------------------------------------------------------------------------
/// The Octane Camera tag's post processing on @p camera, while its "Enable" is on, as layers appended to @p chain (0.4.0;
/// look-alikes, each measured against Octane: docs/reference/c4d-sdk.md, "The Camera tag's post processing"). Octane applies it
/// after the Imager's exposure and before its vignetting (measured), so ExportImager builds these layers before the Octane
/// stage (ImagerChain::octaneLayers), in linear Rec.709.
///
///   bloom          "Lens Glare", Bloom, Linear: the threshold Octane's cutoff (subtracted, as Blender's highlights do), the size
///                  the reach of Octane's halo (about 320 pixels times the spread's end) over the picture's shorter side, the
///                  intensity 0.006 times the bloom power (1.31 times without "Scale with film"): Octane's halo falls as 1 / r^2 in
///                  pixels as Blender's bloom does and grows with the light; ours within 0.96 to 1.12 times Octane's between 8 and
///                  64 pixels from a light on pictures of 256 and 512 pixels
///   glare          "Lens Glare", Streaks: 2 n streaks for Octane's n rays, at its angle + 90 degrees, 5 iterations, a fade of
///                  0.96 (the arm falls to a tenth of its value at 8 pixels at 66 pixels, Octane's at 68), the intensity
///                  0.0031 (3 / n)^0.25 times the glare power (the same light along an arm from 6 to 112 pixels; 1.32 times
///                  without "Scale with film")
///   chromatic aberration  "Lens Chromatic Aberration": a dispersion of 0.5 i^2 for Octane's intensity i, red outside (each
///                  channel's place across an edge within 0.13 pixel at 0.5 and 0.7 of the half picture, i = 1)
///
/// What of these is not translated is added to @p chain's notes (spectral colours, glare blur, spread start, a glare cut short
/// by the spread's end, more than 8 rays). The lens flare, light beams and fog have no counterpart and are named by
/// scene/octane_notes.cpp. Nothing without the tag or with "Enable" off.
//----------------------------------------------------------------------------------------
maxon::Result<void> ReadOctanePost(const cinema::BaseObject* camera, ImagerChain& chain);

//----------------------------------------------------------------------------------------
/// The Octane Camera tag's thin lens on @p camera, in Blender's thin lens's terms (measured against Octane, emitting balls
/// before and behind the focus; docs/reference/c4d-sdk.md): with an "Aperture" A above 0, camera type Thinlens and not
/// orthographic, or the Universal camera in its mode Thinlens (0.5.0: its "Circular" aperture round whatever the blades, its
/// "Polygonal" one as the Thinlens camera's bokeh, the others round and named by scene/octane_notes.cpp), @p values gets CAMERADOF::ON with the tag's "F-stop" as Blender's f-number (Octane keeps the aperture, a radius
/// in centimetres, in step with it and the camera's focal length; the same blur within 1 % at blurs of 30 pixels at focal lengths
/// of 50 to 200 mm), the "Focal depth" as the focus distance and Octane's auto focus (autoFocus, the
/// surface at the picture's middle; the focal depth where there is none), the "Aperture aspect ratio" a as Blender's ratio a with
/// the f-number divided by a (Octane stretches the bokeh upright by a), and with a "Bokeh roundedness" below 0.5 a polygon of the
/// "Bokeh side count" turned as Octane's ("Bokeh rotation" in turns, the other way round). What has no counterpart is named
/// through CAMERANOTE::OCTANE_*. Without such a tag @p values is left as it is. Called after Redshift's and before the Cycles
/// Camera tag, whose checked "Depth of Field" then wins (as over Redshift's, docs/architecture.md, decision 43).
//----------------------------------------------------------------------------------------
void ReadOctaneDepthOfField(const cinema::BaseObject* camera, CameraValues& values);

/// True when the Octane Camera tag on @p camera has a thin lens ReadOctaneDepthOfField translates (for the console's notes:
/// a depth of field that is not translated is named, scene/octane_notes.cpp).
maxon::Bool IsOctaneThinLensTranslated(const cinema::BaseObject* camera);

} // namespace cyclesrender

#endif // CYCLESRENDER_OCTANE_CAMERA_H__
